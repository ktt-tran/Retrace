#include "ui/ReconstructionDialog.h"
#include "core/Uuid.h"

#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

namespace veritas {

ReconstructionDialog::ReconstructionDialog(CaseManager& cm, IPCWorkerClient& worker, QWidget* parent)
    : QDialog(parent), m_cm(cm), m_worker(worker) {
    setWindowTitle("Generate 3D Environment");
    resize(640, 560);
    auto* v = new QVBoxLayout(this);
    auto* intro = new QLabel("Select 15–200+ overlapping photographs of the scene. Processing runs entirely on this "
                             "computer (COLMAP + OpenMVS or AliceVision Meshroom). Originals in the vault are never modified.");
    intro->setWordWrap(true);
    v->addWidget(intro);
    m_photos = new QListWidget;
    for (const auto& e : cm.db().evidence(cm.currentCase().caseId)) {
        if (e.mediaType != MediaType::Photo) continue;
        auto* it = new QListWidgetItem(e.originalFilename);
        it->setData(Qt::UserRole, cm.vault().absolutePath(e.vaultRelPath));
        it->setData(Qt::UserRole + 1, e.fileId);
        it->setCheckState(Qt::Checked);
        m_photos->addItem(it);
    }
    v->addWidget(m_photos, 1);
    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel("Quality preset"));
    m_quality = new QComboBox;
    m_quality->addItem("Draft", "DRAFT");
    m_quality->addItem("Standard", "STANDARD");
    m_quality->addItem("Forensic High", "FORENSIC_HIGH");
    m_quality->setCurrentIndex(1);
    row->addWidget(m_quality);
    row->addStretch();
    v->addLayout(row);
    m_progress = new QProgressBar;
    m_progress->setRange(0, 100);
    m_stage = new QLabel("Idle");
    v->addWidget(m_progress);
    v->addWidget(m_stage);
    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(2000);
    m_log->setStyleSheet("font-family:monospace;font-size:10px");
    v->addWidget(m_log, 1);
    auto* buttons = new QHBoxLayout;
    m_demo = new QPushButton("Load Demo Room (training)");
    m_go = new QPushButton("Generate 3D Environment");
    m_go->setDefault(true);
    m_close = new QPushButton("Close");
    buttons->addWidget(m_demo);
    buttons->addStretch();
    buttons->addWidget(m_go);
    buttons->addWidget(m_close);
    v->addLayout(buttons);

    connect(m_go, &QPushButton::clicked, this, [this] { start(false); });
    connect(m_demo, &QPushButton::clicked, this, [this] { start(true); });
    connect(m_close, &QPushButton::clicked, this, &QDialog::reject);
    connect(&m_worker, &IPCWorkerClient::progress, this, [this](int id, int pct, const QString& stage) {
        if (id != m_requestId) return;
        m_progress->setValue(pct);
        m_stage->setText(stage);
    });
    connect(&m_worker, &IPCWorkerClient::logMessage, this, [this](const QString& l) { m_log->appendPlainText(l); });

    m_worker.call("capabilities", {}, [this](const QJsonValue& r, const QJsonObject& e) {
        if (!e.isEmpty()) {
            m_log->appendPlainText("Worker unavailable: " + e.value("message").toString());
            return;
        }
        const QJsonArray b = r.toObject().value("photogrammetry").toArray();
        m_log->appendPlainText(b.isEmpty() ? "No photogrammetry engine detected (install COLMAP+OpenMVS or Meshroom)."
                                           : "Photogrammetry engines: " + b.toVariantList().first().toString());
    });
}

void ReconstructionDialog::setBusy(bool busy) {
    m_go->setEnabled(!busy);
    m_demo->setEnabled(!busy);
    m_photos->setEnabled(!busy);
}

void ReconstructionDialog::start(bool demo) {
    const QString outDir = QDir(m_cm.modelsDir()).absoluteFilePath(
        (demo ? "demo_" : "recon_") + QDateTime::currentDateTimeUtc().toString("yyyyMMdd_HHmmss"));
    QDir().mkpath(outDir);
    QJsonObject params{{"output_dir", outDir}};
    QJsonArray images, ids;
    if (!demo) {
        for (int i = 0; i < m_photos->count(); ++i)
            if (m_photos->item(i)->checkState() == Qt::Checked) {
                images << m_photos->item(i)->data(Qt::UserRole).toString();
                ids << m_photos->item(i)->data(Qt::UserRole + 1).toString();
            }
        params["image_paths"] = images;
        params["quality"] = m_quality->currentData().toString();
    }
    m_cm.audit(demo ? "DEMO_SCENE_REQUESTED" : "RECONSTRUCTION_STARTED",
               {{"output_dir", QDir(m_cm.caseRoot()).relativeFilePath(outDir)}, {"file_ids", ids},
                {"quality", params.value("quality")}});
    setBusy(true);
    m_progress->setValue(0);
    m_stage->setText("Starting…");
    m_requestId = m_worker.call(demo ? "generate_demo_scene" : "reconstruct_scene", params,
                                [this, demo, outDir](const QJsonValue& r, const QJsonObject& e) { finished(r, e, demo, outDir); });
}

void ReconstructionDialog::finished(const QJsonValue& result, const QJsonObject& error, bool demo, const QString& outDir) {
    setBusy(false);
    if (!error.isEmpty()) {
        const QString msg = error.value("message").toString();
        m_stage->setText("Failed: " + msg);
        m_log->appendPlainText("ERROR: " + msg);
        if (error.contains("data")) m_log->appendPlainText(error.value("data").toObject().value("log_tail").toString());
        m_cm.audit("RECONSTRUCTION_FAILED", {{"error", msg}});
        return;
    }
    const QJsonObject r = result.toObject();
    const QDir root(m_cm.caseRoot());
    SceneAssetRecord s;
    s.assetId = newId();
    s.caseId = m_cm.currentCase().caseId;
    s.visualMeshPath = root.relativeFilePath(r.value("visual_mesh_path").toString());
    s.collisionMeshPath = root.relativeFilePath(r.value("collision_mesh_path").toString());
    s.polygonCount = r.value("polygon_count").toInteger();
    s.createdAt = nowIso();
    m_cm.registerSceneAsset(s);
    m_progress->setValue(100);
    m_stage->setText(QString("Done — %1 polygons (%2)").arg(s.polygonCount).arg(r.value("backend").toString()));
    Q_UNUSED(demo);
    Q_UNUSED(outDir);
    emit sceneReady();
    accept();
}

} // namespace veritas
