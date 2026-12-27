#include "hostprocess.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QUuid>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

HostProcess::HostProcess(QObject *parent) : QObject(parent) {}

HostProcess::~HostProcess() {
    stop();
}

QString HostProcess::defaultHostPath() {
    const QString fromEnv = qEnvironmentVariable("WPB_EXE");
    if (!fromEnv.isEmpty() && QFileInfo::exists(fromEnv)) {
        return fromEnv;
    }
    // "wide.print.book.cli.exe" is the copy tools\shell\build.ps1 leaves in target\release;
    // "wide-print-book-cli.exe" is what a plain `cargo build` produces (Cargo does not allow
    // dots in binary names).
    const QString appDir = QCoreApplication::applicationDirPath();
    QStringList names{QStringLiteral("wide.print.book.cli.exe"), QStringLiteral("wide-print-book-cli.exe")};
    QStringList candidates;
    for (const QString &name : names) candidates << appDir + QLatin1Char('/') + name;
    for (const QString &dir : {QStringLiteral("/../../target/release/"), QStringLiteral("/../../target/debug/"),
                               QStringLiteral("/../../../target/release/"), QStringLiteral("/../../../target/debug/")}) {
        for (const QString &name : names) candidates << appDir + dir + name;
    }
    for (const QString &candidate : candidates) {
        if (QFileInfo::exists(candidate)) {
            return QDir::cleanPath(candidate);
        }
    }
    for (const QString &name : names) {
        const QString onPath = QStandardPaths::findExecutable(name);
        if (!onPath.isEmpty()) return onPath;
    }
    return QStringLiteral("wide.print.book.cli.exe");
}

bool HostProcess::isRunning() const {
    return m_process && m_process->state() != QProcess::NotRunning && m_rpc.isConnected();
}

void HostProcess::stop() {
    m_rpc.detach();
    if (m_process) {
        m_process->disconnect(this);
        if (m_process->state() != QProcess::NotRunning) {
            m_process->terminate();
            if (!m_process->waitForFinished(1500)) {
                m_process->kill();
                m_process->waitForFinished(1000);
            }
        }
        delete m_process;
        m_process = nullptr;
    }
}

bool HostProcess::start(const QString &hostExe, QString *error) {
    stop();
    m_hostExe = hostExe;
    m_hostError.clear();
    const QString token = QUuid::createUuid().toString(QUuid::WithoutBraces).remove('-');

    m_process = new QProcess(this);
    m_process->setProcessChannelMode(QProcess::SeparateChannels);
#ifdef Q_OS_WIN
    // The CLI host is a console program: make sure it never opens a console window of its own.
    m_process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) { args->flags |= CREATE_NO_WINDOW; });
#endif
    m_process->start(hostExe, {QStringLiteral("serve"), QStringLiteral("--token"), token});
    if (!m_process->waitForStarted(5000)) {
        if (error) *error = QStringLiteral("cannot start %1: %2").arg(hostExe, m_process->errorString());
        stop();
        return false;
    }

    QElapsedTimer timer;
    timer.start();
    QByteArray buffer;
    while (timer.elapsed() < 10000) {
        if (m_process->state() == QProcess::NotRunning) {
            m_hostError = QString::fromUtf8(m_process->readAllStandardError()).trimmed();
            break;
        }
        if (m_process->waitForReadyRead(200)) {
            buffer += m_process->readAllStandardOutput();
            int nl;
            while ((nl = buffer.indexOf('\n')) >= 0) {
                const QByteArray line = buffer.left(nl).trimmed();
                buffer.remove(0, nl + 1);
                if (!line.startsWith("WPB_READY ")) continue;
                const QJsonObject ready = QJsonDocument::fromJson(line.mid(10)).object();
                const quint16 port = static_cast<quint16>(ready.value(QStringLiteral("port")).toInt());
                QString attachError;
                if (port > 0 && m_rpc.attach(port, token, &attachError)) {
                    return true;
                }
                m_hostError = attachError;
            }
        }
    }
    if (m_hostError.isEmpty()) m_hostError = QString::fromUtf8(m_process->readAllStandardError()).trimmed();
    if (m_hostError.isEmpty()) m_hostError = QStringLiteral("host did not report a listening port");
    if (error) *error = QStringLiteral("wide.print.book host failed to start: %1").arg(m_hostError);
    stop();
    return false;
}
