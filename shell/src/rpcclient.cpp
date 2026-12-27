#include "rpcclient.h"

#include <QJsonDocument>
#include <QJsonParseError>
#include <QTimer>

struct RpcClient::RpcPending {
    QString method;
    qint64 id = 0;
    std::function<void(const RpcReply &)> done;
    QTimer *timer = nullptr;
    ~RpcPending() {
        if (timer) timer->deleteLater();
    }
};

namespace {

RpcReply parseReply(const QByteArray &line, qint64 expectedId, bool *stale = nullptr) {
    RpcReply reply;
    if (stale) *stale = false;
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(line, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        reply.error = QStringLiteral("invalid reply from host: %1").arg(parseError.errorString());
        return reply;
    }
    const QJsonObject object = doc.object();
    if (object.value(QStringLiteral("id")).toInteger(-1) != expectedId) {
        // A reply to an earlier request: the line stream is out of step and cannot be trusted.
        reply.error = QStringLiteral("unexpected reply from host (request id mismatch)");
        if (stale) *stale = true;
        return reply;
    }
    if (object.contains(QStringLiteral("error"))) {
        const QJsonValue e = object.value(QStringLiteral("error"));
        reply.error = e.isObject() ? e.toObject().value(QStringLiteral("message")).toString() : e.toString();
        return reply;
    }
    reply.ok = true;
    reply.result = object.value(QStringLiteral("result"));
    return reply;
}

} // namespace

RpcClient::RpcClient(QObject *parent) : QObject(parent) {
    connect(&m_socket, &QTcpSocket::readyRead, this, [this] { onReadyRead(); });
    connect(&m_socket, &QTcpSocket::disconnected, this, [this] { onDisconnected(); });
}

RpcClient::~RpcClient() = default;

bool RpcClient::attach(quint16 port, const QString &token, QString *error) {
    detach();
    m_socket.connectToHost(QStringLiteral("127.0.0.1"), port);
    if (!m_socket.waitForConnected(3000)) {
        if (error) *error = QStringLiteral("cannot connect to 127.0.0.1:%1: %2").arg(port).arg(m_socket.errorString());
        return false;
    }
    const QJsonObject handshake{{QStringLiteral("token"), token}};
    m_socket.write(QJsonDocument(handshake).toJson(QJsonDocument::Compact) + '\n');
    m_socket.flush();
    QByteArray line;
    if (!readLine(line, 5000)) {
        if (error) *error = QStringLiteral("IPC handshake timed out");
        detach();
        return false;
    }
    const QJsonObject reply = QJsonDocument::fromJson(line).object();
    if (reply.value(QStringLiteral("ok")).toBool() != true) {
        if (error) *error = QStringLiteral("IPC handshake rejected: %1").arg(QString::fromUtf8(line.trimmed()));
        detach();
        return false;
    }
    return true;
}

void RpcClient::detach() {
    m_pending.reset(); // an in-flight async call is dropped silently
    if (m_socket.state() != QAbstractSocket::UnconnectedState) {
        m_socket.disconnectFromHost();
    }
    m_buffer.clear();
    m_scanFrom = 0;
}

bool RpcClient::isConnected() const {
    return m_socket.state() == QAbstractSocket::ConnectedState;
}

// Takes one complete line out of m_buffer without rescanning the bytes already searched.
bool RpcClient::takeLine(QByteArray &line) {
    const qsizetype newline = m_buffer.indexOf('\n', m_scanFrom);
    if (newline < 0) {
        m_scanFrom = m_buffer.size();
        return false;
    }
    line = m_buffer.left(newline);
    if (line.endsWith('\r')) line.chop(1);
    m_buffer.remove(0, newline + 1);
    m_scanFrom = 0;
    return true;
}

bool RpcClient::readLine(QByteArray &line, int timeoutMs) {
    while (!takeLine(line)) {
        if (!m_socket.waitForReadyRead(timeoutMs)) {
            return false;
        }
        m_buffer += m_socket.readAll();
    }
    return true;
}

RpcReply RpcClient::call(const QString &method, const QJsonObject &params) {
    RpcReply reply;
    if (m_pending) {
        reply.error = QStringLiteral("the host is still answering \"%1\"").arg(m_pending->method);
        return reply;
    }
    if (!isConnected()) {
        reply.error = QStringLiteral("not connected to the wide.print.book host");
        return reply;
    }
    const qint64 id = m_nextId++;
    const QJsonObject request{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), id},
        {QStringLiteral("method"), method},
        {QStringLiteral("params"), params},
    };
    m_socket.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
    if (!m_socket.waitForBytesWritten(10000)) {
        reply.error = QStringLiteral("cannot send request: %1").arg(m_socket.errorString());
        detach(); // the request may be half sent; the connection can no longer be trusted
        return reply;
    }
    QByteArray line;
    if (!readLine(line, 180000)) {
        reply.error = QStringLiteral("host did not answer \"%1\" in time").arg(method);
        detach(); // a late reply would otherwise be read as the answer to the next call
        return reply;
    }
    bool stale = false;
    reply = parseReply(line, id, &stale);
    if (stale) detach();
    return reply;
}

void RpcClient::callAsync(const QString &method, const QJsonObject &params, std::function<void(const RpcReply &)> done, int timeoutMs) {
    auto fail = [&done](const QString &error) {
        RpcReply reply;
        reply.error = error;
        if (done) done(reply);
    };
    if (m_pending) {
        fail(QStringLiteral("the host is still answering \"%1\"").arg(m_pending->method));
        return;
    }
    if (!isConnected()) {
        fail(QStringLiteral("not connected to the wide.print.book host"));
        return;
    }
    const qint64 id = m_nextId++;
    auto pending = std::make_unique<RpcPending>();
    pending->method = method;
    pending->id = id;
    pending->done = std::move(done);
    QTimer *timer = new QTimer(this);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, this, [this, timer] { onTimeout(timer); });
    pending->timer = timer;
    m_pending = std::move(pending);

    const QJsonObject request{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), id},
        {QStringLiteral("method"), method},
        {QStringLiteral("params"), params},
    };
    if (m_socket.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n') < 0) {
        auto p = std::move(m_pending);
        RpcReply reply;
        reply.error = QStringLiteral("cannot send request: %1").arg(m_socket.errorString());
        if (p && p->done) p->done(reply);
        return;
    }
    timer->start(timeoutMs);
}

void RpcClient::onReadyRead() {
    if (!m_pending) return; // a synchronous call() owns the socket
    m_buffer += m_socket.readAll();
    QByteArray line;
    if (!takeLine(line)) return;
    auto p = std::move(m_pending);
    bool stale = false;
    const RpcReply reply = parseReply(line, p ? p->id : -1, &stale);
    if (stale) detach();
    if (p && p->done) p->done(reply);
}

void RpcClient::onDisconnected() {
    if (!m_pending) return;
    auto p = std::move(m_pending);
    m_buffer.clear();
    m_scanFrom = 0;
    RpcReply reply;
    reply.error = QStringLiteral("host closed the connection while answering \"%1\"").arg(p->method);
    if (p->done) p->done(reply);
}

void RpcClient::onTimeout(QTimer *timer) {
    if (!m_pending || m_pending->timer != timer) return;
    auto p = std::move(m_pending);
    // The reply may still arrive later, so the connection can no longer be trusted line by line.
    detach();
    RpcReply reply;
    reply.error = QStringLiteral("host did not answer \"%1\" in time").arg(p->method);
    if (p->done) p->done(reply);
}
