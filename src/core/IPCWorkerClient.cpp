#include "core/IPCWorkerClient.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QStandardPaths>

namespace veritas {

IPCWorkerClient::IPCWorkerClient(QObject* parent) : QObject(parent) {
    connect(&m_proc, &QProcess::readyReadStandardOutput, this, &IPCWorkerClient::onReadyRead);
    connect(&m_proc, &QProcess::readyReadStandardError, this, [this] {
        for (const auto& line : m_proc.readAllStandardError().split('\n'))
            if (!line.trimmed().isEmpty()) emit logMessage(QString::fromUtf8(line));
    });
    connect(&m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
        emit workerError("Python worker: " + m_proc.errorString());
    });
    connect(&m_proc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        auto pending = std::move(m_pending);
        m_pending.clear();
        for (auto& [id, cb] : pending)
            cb({}, QJsonObject{{"code", -32000}, {"message", QString("Worker exited (code %1)").arg(code)}});
    });
}

IPCWorkerClient::~IPCWorkerClient() { stop(); }

QString IPCWorkerClient::defaultPython() {
    const QString env = qEnvironmentVariable("VERITAS_PYTHON");
    if (!env.isEmpty()) return env;
    const QString bundled = QCoreApplication::applicationDirPath() + "/worker/python/python.exe";
    if (QFileInfo::exists(bundled)) return bundled;
    for (const char* name : {"python3", "python"}) {
        const QString p = QStandardPaths::findExecutable(name);
        if (!p.isEmpty()) return p;
    }
    return "python";
}

QString IPCWorkerClient::defaultWorkerScript() {
    const QString nextToExe = QCoreApplication::applicationDirPath() + "/worker/worker_server.py";
    if (QFileInfo::exists(nextToExe)) return nextToExe;
    return QStringLiteral(VERITAS_WORKER_DIR) + "/worker_server.py";
}

bool IPCWorkerClient::start(const QString& python, const QString& script) {
    if (isRunning()) return true;
    m_proc.setProgram(python);
    m_proc.setArguments({"-u", script});
    m_proc.setWorkingDirectory(QFileInfo(script).absolutePath());
    m_proc.start();
    return m_proc.waitForStarted(5000);
}

void IPCWorkerClient::stop() {
    if (m_proc.state() == QProcess::NotRunning) return;
    m_proc.closeWriteChannel();
    if (!m_proc.waitForFinished(2000)) {
        m_proc.kill();
        m_proc.waitForFinished(1000);
    }
}

int IPCWorkerClient::call(const QString& method, const QJsonObject& params, ResultCallback cb) {
    const int id = m_nextId++;
    if (!isRunning() && !start()) {
        cb({}, QJsonObject{{"code", -32001}, {"message", "Python worker is not running"}});
        return id;
    }
    m_pending[id] = std::move(cb);
    const QJsonObject req{{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}};
    m_proc.write(QJsonDocument(req).toJson(QJsonDocument::Compact) + '\n');
    return id;
}

void IPCWorkerClient::onReadyRead() {
    m_buffer += m_proc.readAllStandardOutput();
    int nl;
    while ((nl = m_buffer.indexOf('\n')) >= 0) {
        const QByteArray line = m_buffer.left(nl).trimmed();
        m_buffer.remove(0, nl + 1);
        if (line.isEmpty()) continue;
        QJsonParseError err{};
        const auto doc = QJsonDocument::fromJson(line, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) {
            emit logMessage(QString::fromUtf8(line));
            continue;
        }
        handleMessage(doc.object());
    }
}

void IPCWorkerClient::handleMessage(const QJsonObject& msg) {
    if (!msg.contains("id") || msg.value("id").isNull()) {
        const QString method = msg.value("method").toString();
        const QJsonObject params = msg.value("params").toObject();
        if (method == "reconstruction_progress")
            emit progress(params.value("id").toInt(), params.value("percent").toInt(),
                          params.value("stage").toString());
        emit notification(method, params);
        return;
    }
    const int id = msg.value("id").toInt();
    auto it = m_pending.find(id);
    if (it == m_pending.end()) return;
    auto cb = std::move(it->second);
    m_pending.erase(it);
    cb(msg.value("result"), msg.value("error").toObject());
}

} // namespace veritas
