#pragma once

#include "rpcclient.h"

#include <QByteArray>
#include <QObject>
#include <QProcess>
#include <QString>

/// Owns the `wide.print.book.cli.exe serve` child process and the JSON-RPC connection to it.
class HostProcess : public QObject {
    Q_OBJECT
public:
    explicit HostProcess(QObject *parent = nullptr);
    ~HostProcess() override;

    /// The CLI host (wide.print.book.cli.exe / wide-print-book-cli.exe) from --host / WPB_EXE /
    /// next to the shell / target\debug or release / PATH.
    static QString defaultHostPath();

    bool start(const QString &hostExe, QString *error);
    void stop();
    bool isRunning() const;

    RpcClient &rpc() { return m_rpc; }
    QString hostError() const { return m_hostError; }
    QString hostPath() const { return m_hostExe; }

private:
    QProcess *m_process = nullptr;
    RpcClient m_rpc;
    QString m_hostError;
    QString m_hostExe;
};
