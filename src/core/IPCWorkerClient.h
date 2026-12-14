#pragma once
// Spawns the local Python worker and speaks newline-delimited JSON-RPC 2.0
// over its stdin/stdout. Nothing leaves the machine.
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QProcess>
#include <functional>
#include <map>

namespace veritas {

class IPCWorkerClient : public QObject {
    Q_OBJECT
public:
    using ResultCallback = std::function<void(const QJsonValue& result, const QJsonObject& error)>;

    explicit IPCWorkerClient(QObject* parent = nullptr);
    ~IPCWorkerClient() override;

    // Python interpreter: $VERITAS_PYTHON, else bundled worker/python, else python3/python on PATH.
    static QString defaultPython();
    static QString defaultWorkerScript();

    bool start(const QString& python = defaultPython(), const QString& script = defaultWorkerScript());
    void stop();
    bool isRunning() const { return m_proc.state() == QProcess::Running; }

    int call(const QString& method, const QJsonObject& params, ResultCallback cb);

signals:
    void progress(int requestId, int percent, const QString& stage);
    void notification(const QString& method, const QJsonObject& params);
    void logMessage(const QString& line);
    void workerError(const QString& message);

private:
    void onReadyRead();
    void handleMessage(const QJsonObject& msg);

    QProcess m_proc;
    QByteArray m_buffer;
    int m_nextId = 100;
    std::map<int, ResultCallback> m_pending;
};

} // namespace veritas
