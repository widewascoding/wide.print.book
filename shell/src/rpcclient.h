#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QString>
#include <QTcpSocket>

#include <functional>
#include <memory>

class QTimer;

struct RpcReply {
    bool ok = false;
    QJsonValue result;
    QString error;
};

/// Newline-delimited JSON-RPC 2.0 client for a running `wide.print.book.cli serve` host.
/// Most calls are synchronous (blocking). `callAsync` sends one request and returns to the
/// event loop; the reply (or error) is delivered to the callback from the socket's signals.
class RpcClient : public QObject {
public:
    explicit RpcClient(QObject *parent = nullptr);
    ~RpcClient() override;

    bool attach(quint16 port, const QString &token, QString *error);
    void detach();
    bool isConnected() const;
    bool isBusy() const { return m_pending != nullptr; }

    RpcReply call(const QString &method, const QJsonObject &params = QJsonObject());
    /// Send `method` without blocking. `done` is invoked exactly once, unless detach() is called
    /// first (then it is dropped silently). The callback runs before the next request may start,
    /// so it is safe for it to issue a synchronous call().
    void callAsync(const QString &method, const QJsonObject &params, std::function<void(const RpcReply &)> done, int timeoutMs = 180000);

private:
    struct RpcPending;
    bool readLine(QByteArray &line, int timeoutMs);
    bool takeLine(QByteArray &line);
    void onReadyRead();
    void onDisconnected();
    void onTimeout(QTimer *timer);

    QTcpSocket m_socket;
    QByteArray m_buffer;
    qint64 m_nextId = 1;
    qsizetype m_scanFrom = 0; // where to resume the search for '\n' in m_buffer
    std::unique_ptr<RpcPending> m_pending;
};
