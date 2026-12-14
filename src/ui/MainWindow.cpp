#include "ui/MainWindow.h"
#include "core/Uuid.h"
#include "forensics/EvidencePinTool.h"
#include "forensics/MeasurementTool.h"
#include "forensics/ScaleCalibrator.h"
#include "forensics/TrajectoryTool.h"
#include "ui/CaseDialogs.h"
#include "ui/EvidenceDock.h"
#include "ui/PropertiesDock.h"
#include "ui/ReconstructionDialog.h"
#include "ui/ReportExporter.h"
#include "ui/TimelineDock.h"
#include "ui/TrainingDock.h"
#include "viewport/LightingSystem.h"
#include "viewport/SceneLoader.h"

#include <QActionGroup>
#include <QCryptographicHash>
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QEventLoop>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>

namespace veritas {

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle("Veritas 3D — Forensic Scene Reconstruction & Behavioral Simulation");
    resize(1600, 960);
    m_tl.setDuration(30);
    buildUi();

    connect(&m_cm, &CaseManager::caseOpened, this, &MainWindow::onCaseOpened);
    connect(&m_cm, &CaseManager::caseClosed, this, &MainWindow::onCaseClosed);
    connect(&m_cm, &CaseManager::evidenceChanged, m_evidence, &EvidenceDock::refresh);
    connect(&m_cm, &CaseManager::markersChanged, this, [this] { reloadMarkers(); m_evidence->refreshOutliner(); });
    connect(&m_cm, &CaseManager::measurementsChanged, this, [this] { reloadMeasurements(); m_evidence->refreshOutliner(); });
    connect(&m_cm, &CaseManager::actorsChanged, this, [this] {
        reloadActors();
        m_evidence->refreshOutliner();
        m_props->refreshActorKeyframes();
    });
    connect(&m_cm, &CaseManager::sceneChanged, this, &MainWindow::loadScene);
    connect(&m_training, &TrainingManager::changed, this, [this] {
        if (!m_cm.isOpen()) return;
        if (!m_selMarker.isEmpty() && m_training.role() == TrainingRole::Student && m_training.isClue(m_selMarker))
            clearSelection();
        reloadMarkers();
        reloadMeasurements();
        reloadActors();
        m_evidence->refreshOutliner();
        updateModeBadge();
    });
    connect(&m_cm, &CaseManager::caseInfoChanged, this, [this] {
        updateLighting();
        setWindowTitle("Veritas 3D — " + m_cm.currentCase().title);
    });
    connect(&m_tl, &TimelineEngine::timeChanged, this, [this] {
        updateActorVisuals();
        updateHud();
    });
    connect(&m_worker, &IPCWorkerClient::workerError, this, [this](const QString& m) { status(m); });

    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this] {
        const double dt = m_clock.restart() / 1000.0;
        m_tl.advance(std::min(dt, 0.25));
    });
    m_clock.start();
    timer->start(16);
    onCaseClosed();
}

MainWindow::~MainWindow() {
    m_worker.stop();
    m_cm.closeCase();
}

// ---------------------------------------------------------------- UI construction

void MainWindow::buildUi() {
    m_view = new ViewportWidget(this);
    setCentralWidget(m_view);
    m_evidence = new EvidenceDock(m_cm, this);
    m_props = new PropertiesDock(m_cm, this);
    m_timeline = new TimelineDock(m_tl, m_am, this);
    addDockWidget(Qt::LeftDockWidgetArea, m_evidence);
    addDockWidget(Qt::RightDockWidgetArea, m_props);
    addDockWidget(Qt::BottomDockWidgetArea, m_timeline);
    m_evidence->setTraining(&m_training);
    m_trainingDock = new TrainingDock(m_cm, m_training, this);
    addDockWidget(Qt::RightDockWidgetArea, m_trainingDock);
    tabifyDockWidget(m_props, m_trainingDock);
    m_props->raise();
    m_trainingDock->hide();
    resizeDocks({m_evidence, m_props}, {340, 360}, Qt::Horizontal);
    resizeDocks({m_timeline}, {190}, Qt::Vertical);
    buildToolbar();

    connect(m_view, &ViewportWidget::surfaceClicked, this, &MainWindow::onSurfaceClicked);
    connect(m_evidence, &EvidenceDock::markerSelected, this, &MainWindow::selectMarker);
    connect(m_evidence, &EvidenceDock::measurementSelected, this, &MainWindow::selectMeasurement);
    connect(m_evidence, &EvidenceDock::actorSelected, this, &MainWindow::selectActor);
    connect(m_evidence, &EvidenceDock::keyframeSelected, this, [this](const QString& a, const QString& k) {
        selectActor(a);
        m_selKeyframe = k;
        for (const auto& kf : m_am.keyframes(a))
            if (kf.keyframeId == k) m_tl.seek(kf.timestampSec);
        m_timeline->view()->setSelection(a, k);
    });
    connect(m_evidence, &EvidenceDock::statusMessage, this, &MainWindow::status);
    connect(m_trainingDock, &TrainingDock::statusMessage, this, &MainWindow::status);
    connect(m_trainingDock, &TrainingDock::markerSelected, this, &MainWindow::selectMarker);
    connect(m_props, &PropertiesDock::statusMessage, this, &MainWindow::status);
    connect(m_props, &PropertiesDock::openEvidence, m_evidence, &EvidenceDock::showFile);
    connect(m_props, &PropertiesDock::lightingChanged, this, &MainWindow::updateLighting);
    connect(m_props, &PropertiesDock::entityDeleted, this, &MainWindow::clearSelection);
    connect(m_props, &PropertiesDock::povRequested, this, [this](const QString& id) {
        m_view->setPovActor(id);
        setCameraMode(CameraMode::ActorPOV);
    });
    connect(m_props, &PropertiesDock::keyframeAtPlayheadRequested, this,
            [this](const QString& id, const QString& action) { upsertKeyframeAtPlayhead(id, nullptr, action); });
    connect(m_props, &PropertiesDock::placeKeyframeToolRequested, this, [this](const QString& id) {
        m_toolActor = id;
        setTool(Tool::PlaceKeyframe);
    });
    connect(m_props, &PropertiesDock::ikToolRequested, this, [this](const QString& id, const QString& hand) {
        m_toolActor = id;
        m_ikHand = hand;
        setTool(Tool::IkTarget);
    });
    connect(m_props, &PropertiesDock::clearIkRequested, this,
            [this](const QString& id) { upsertKeyframeAtPlayhead(id, nullptr, {}, std::nullopt, true); });
    connect(m_props, &PropertiesDock::keyframeSelected, this, [this](const QString& a, const QString& k) {
        m_selKeyframe = k;
        for (const auto& kf : m_am.keyframes(a))
            if (kf.keyframeId == k) m_tl.seek(kf.timestampSec);
        m_timeline->view()->setSelection(a, k);
    });
    connect(m_props, &PropertiesDock::generateTimelineRequested, this, &MainWindow::generateTimeline);
    connect(m_timeline->view(), &TimelineView::keyframeClicked, this, [this](const QString& a, const QString& k) {
        selectActor(a);
        m_selKeyframe = k;
        m_timeline->view()->setSelection(a, k);
    });
    connect(m_timeline->view(), &TimelineView::actorClicked, this, &MainWindow::selectActor);
    statusBar()->showMessage("Ready");
}

void MainWindow::buildToolbar() {
    auto* fileMenu = menuBar()->addMenu("&Case");
    auto* sceneMenu = menuBar()->addMenu("&Scene");
    auto* tb = addToolBar("Main");
    tb->setObjectName("MainToolbar");
    tb->setToolButtonStyle(Qt::ToolButtonTextOnly);

    auto* actNew = fileMenu->addAction("New Case…", QKeySequence::New, this, &MainWindow::newCase);
    auto* actOpen = fileMenu->addAction("Open Case…", QKeySequence::Open, this, &MainWindow::openCase);
    auto* actSave = fileMenu->addAction("Save", QKeySequence::Save, this, &MainWindow::saveCase);
    fileMenu->addSeparator();
    auto* actPdf = fileMenu->addAction("Export PDF Dossier…", this, &MainWindow::exportPdfInteractive);
    fileMenu->addSeparator();
    fileMenu->addAction("Close Case", this, [this] { m_cm.closeCase(); });
    fileMenu->addAction("Quit", QKeySequence::Quit, this, &QWidget::close);
    auto* actRecon = sceneMenu->addAction("Generate 3D Environment from Photos…", this, &MainWindow::reconstruct);
    auto* actMesh = sceneMenu->addAction("Import Existing Mesh (.glb/.obj)…", this, &MainWindow::importMeshFile);
    auto* actFrame = sceneMenu->addAction("Frame Scene", QKeySequence(Qt::Key_F), this, [this] { m_view->frameScene(); });
    auto* actCut = sceneMenu->addAction("Section Cut (hide ceiling in overview cameras)");
    actCut->setCheckable(true);
    actCut->setChecked(true);
    connect(actCut, &QAction::toggled, m_view, &ViewportWidget::setSectionCut);
    m_caseActions = {actSave, actPdf, actRecon, actMesh, actFrame};

    tb->addAction(actNew);
    tb->addAction(actOpen);
    tb->addAction(actSave);
    tb->addSeparator();
    m_modeBadge = new QLabel("  NO CASE  ");
    tb->addWidget(m_modeBadge);
    tb->addSeparator();

    m_toolGroup = new QActionGroup(this);
    const std::vector<std::pair<Tool, QString>> tools{
        {Tool::Select, "Select"},           {Tool::Calibrate, "Calibrate Scale"}, {Tool::Pin, "Pin Evidence"},
        {Tool::Ruler, "Laser Ruler"},       {Tool::Trajectory, "Trajectory Ray"}, {Tool::SpawnActor, "Spawn Actor"},
    };
    for (const auto& [t, name] : tools) {
        auto* a = tb->addAction(name);
        a->setCheckable(true);
        m_toolGroup->addAction(a);
        m_toolActions[t] = a;
        m_caseActions << a;
        connect(a, &QAction::triggered, this, [this, t = t] { setTool(t); });
    }
    m_toolActions[Tool::Select]->setChecked(true);
    tb->addSeparator();
    m_camGroup = new QActionGroup(this);
    const std::vector<std::pair<CameraMode, QString>> cams{{CameraMode::Orbit, "Orbit"},
                                                           {CameraMode::FreeFly, "Free-Fly"},
                                                           {CameraMode::TopDownOrtho, "Top-Down Ortho"},
                                                           {CameraMode::ActorPOV, "Actor Eye-POV"}};
    for (const auto& [m, name] : cams) {
        auto* a = tb->addAction(name);
        a->setCheckable(true);
        m_camGroup->addAction(a);
        m_camActions[m] = a;
        connect(a, &QAction::triggered, this, [this, m = m] {
            if (m == CameraMode::ActorPOV) {
                if (m_selActor.isEmpty()) {
                    status("Select an actor first, then switch to Actor Eye-POV");
                    m_camActions[m_view->camera().mode()]->setChecked(true);
                    return;
                }
                m_view->setPovActor(m_selActor);
            }
            setCameraMode(m);
        });
    }
    m_camActions[CameraMode::Orbit]->setChecked(true);
    tb->addSeparator();
    tb->addAction(actPdf);
}

// ---------------------------------------------------------------- case lifecycle

void MainWindow::newCase() {
    NewCaseDialog dlg(this);
    if (dlg.exec() != QDialog::Accepted) return;
    if (!createCaseAt(dlg.parentDir(), dlg.title(), dlg.mode(), dlg.passphrase(), dlg.operatorName()))
        return;
}

bool MainWindow::createCaseAt(const QString& parentDir, const QString& title, CaseMode mode, const QString& pass,
                              const QString& op) {
    QString err;
    if (!m_cm.createCase(parentDir, title, mode, pass, op, &err)) {
        QMessageBox::critical(this, "Create case failed", err);
        return false;
    }
    status("Created case at " + m_cm.caseRoot());
    return true;
}

void MainWindow::openCase() {
    const QString dir = QFileDialog::getExistingDirectory(this, "Open case folder (*.vcase)");
    if (dir.isEmpty()) return;
    OpenCaseDialog dlg(dir, this);
    if (dlg.exec() != QDialog::Accepted) return;
    openCaseFolder(dir, dlg.passphrase(), dlg.operatorName());
}

bool MainWindow::openCaseFolder(const QString& folder, const QString& pass, const QString& op) {
    QString err;
    if (!m_cm.openCase(folder, pass, op, &err)) {
        QMessageBox::critical(this, "Open case failed", err);
        return false;
    }
    if (m_cm.db().verifyAuditChain(m_cm.currentCase().caseId) >= 0)
        QMessageBox::warning(this, "Audit log integrity",
                             "The audit log hash chain is BROKEN. The case database may have been tampered with.");
    return true;
}

void MainWindow::saveCase() {
    if (!m_cm.isOpen()) return;
    // Every edit is committed immediately; Save records an explicit checkpoint.
    m_cm.audit("CASE_SAVED", {{"evidence_files", int(m_cm.db().evidence(m_cm.currentCase().caseId).size())}});
    status("Case saved (all changes are committed to the encrypted database as you work)");
}

void MainWindow::onCaseOpened() {
    const bool forensic = m_cm.isForensic();
    updateModeBadge();
    m_trainingDock->setVisible(!forensic);
    if (!forensic) m_trainingDock->refresh();
    for (auto* a : m_caseActions) a->setEnabled(true);
    setWindowTitle("Veritas 3D — " + m_cm.currentCase().title);
    clearSelection();
    m_evidence->refresh();
    m_props->showCase();
    m_tl.pause();
    m_tl.seek(0);
    loadScene();
    reloadMarkers();
    reloadMeasurements();
    reloadActors();
    updateLighting();
    m_worker.start();
}

void MainWindow::updateModeBadge() {
    if (!m_cm.isOpen()) return;
    const bool forensic = m_cm.isForensic();
    const bool student = !forensic && m_training.role() == TrainingRole::Student;
    m_modeBadge->setText(forensic  ? "  🔒 FORENSIC LOCKED  "
                         : student ? "  🎓 TRAINING · STUDENT  "
                                   : "  🎓 TRAINING · INSTRUCTOR  ");
    m_modeBadge->setStyleSheet(forensic  ? "background:#7f1d1d;color:white;font-weight:bold;border-radius:4px"
                               : student ? "background:#065f46;color:white;font-weight:bold;border-radius:4px"
                                         : "background:#1e3a8a;color:white;font-weight:bold;border-radius:4px");
}

void MainWindow::onCaseClosed() {
    m_trainingDock->hide();
    m_modeBadge->setText("  NO CASE  ");
    m_modeBadge->setStyleSheet("background:#374151;color:white;border-radius:4px");
    for (auto* a : m_caseActions) a->setEnabled(false);
    m_rawMesh.reset();
    m_rawTris.clear();
    m_world.clear();
    m_nav.clear();
    m_am.setActors({});
    m_markers.clear();
    m_view->setSceneMesh(nullptr);
    m_view->setSceneBounds({});
    m_view->setMarkers({}, {});
    m_view->setMeasurements({});
    m_view->setActors({});
    m_view->setLighting(std::nullopt);
    m_evidence->refresh();
    m_props->showCase();
    updateHud();
}

void MainWindow::closeEvent(QCloseEvent* e) {
    m_cm.closeCase();
    e->accept();
}

void MainWindow::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Space) m_tl.togglePlay();
    else if (e->key() == Qt::Key_Escape) setTool(Tool::Select);
    else if (e->key() == Qt::Key_Period) m_tl.stepFrame(1);
    else if (e->key() == Qt::Key_Comma) m_tl.stepFrame(-1);
    else QMainWindow::keyPressEvent(e);
}

// ---------------------------------------------------------------- scene

void MainWindow::reconstruct() {
    ReconstructionDialog dlg(m_cm, m_worker, this);
    dlg.exec();
}

void MainWindow::loadDemoSceneBlocking() {
    const QString outDir = QDir(m_cm.modelsDir()).absoluteFilePath("demo_" + QDateTime::currentDateTimeUtc().toString("yyyyMMdd_HHmmss"));
    QEventLoop loop;
    QJsonObject res, err;
    m_worker.call("generate_demo_scene", {{"output_dir", outDir}}, [&](const QJsonValue& r, const QJsonObject& e) {
        res = r.toObject();
        err = e;
        loop.quit();
    });
    QTimer::singleShot(30000, &loop, &QEventLoop::quit);
    loop.exec();
    if (!err.isEmpty() || res.isEmpty()) {
        status("Demo scene failed: " + err.value("message").toString());
        return;
    }
    const QDir root(m_cm.caseRoot());
    m_cm.registerSceneAsset({newId(), m_cm.currentCase().caseId, root.relativeFilePath(res.value("visual_mesh_path").toString()),
                             root.relativeFilePath(res.value("collision_mesh_path").toString()),
                             res.value("polygon_count").toInteger(), nowIso()});
}

void MainWindow::importMeshFile() {
    const QString src = QFileDialog::getOpenFileName(this, "Import mesh", {}, "3D meshes (*.glb *.gltf *.obj *.ply *.fbx)");
    if (src.isEmpty()) return;
    const QString dir = QDir(m_cm.modelsDir()).absoluteFilePath("import_" + QDateTime::currentDateTimeUtc().toString("yyyyMMdd_HHmmss"));
    QDir().mkpath(dir);
    const QString dst = dir + "/" + QFileInfo(src).fileName();
    if (!QFile::copy(src, dst)) {
        QMessageBox::warning(this, "Import failed", "Could not copy " + src);
        return;
    }
    // Bring companion files for .obj/.gltf (materials, textures, buffers) along.
    for (const QFileInfo& fi : QDir(QFileInfo(src).absolutePath()).entryInfoList(
             {"*.mtl", "*.bin", "*.png", "*.jpg", "*.jpeg"}, QDir::Files))
        QFile::copy(fi.absoluteFilePath(), dir + "/" + fi.fileName());
    QString err;
    auto mesh = SceneLoader::loadVisual(dst, &err);
    if (!mesh) {
        QMessageBox::warning(this, "Import failed", err);
        return;
    }
    const QDir root(m_cm.caseRoot());
    m_cm.registerSceneAsset({newId(), m_cm.currentCase().caseId, root.relativeFilePath(dst), root.relativeFilePath(dst),
                             qint64(mesh->triangleCount()), nowIso()});
}

void MainWindow::loadScene() {
    m_rawMesh.reset();
    m_rawTris.clear();
    m_sceneDir.clear();
    if (!m_cm.isOpen()) return;
    if (auto asset = m_cm.db().latestSceneAsset(m_cm.currentCase().caseId)) {
        const QDir root(m_cm.caseRoot());
        QString err;
        auto mesh = SceneLoader::loadVisual(root.absoluteFilePath(asset->visualMeshPath), &err);
        if (mesh) {
            m_rawMesh = std::make_shared<SceneMesh>(std::move(*mesh));
            const QString colPath = asset->collisionMeshPath.isEmpty() ? asset->visualMeshPath : asset->collisionMeshPath;
            auto tris = SceneLoader::loadTriangles(root.absoluteFilePath(colPath), &err);
            m_rawTris = tris ? std::move(*tris) : SceneLoader::trianglesFromMesh(*m_rawMesh);
            m_sceneDir = QFileInfo(root.absoluteFilePath(asset->visualMeshPath)).absolutePath();
        } else {
            status("Could not load scene mesh: " + err);
        }
    }
    applySceneScale();
    m_view->frameScene();
}

void MainWindow::applySceneScale() {
    const double s = m_cm.isOpen() ? m_cm.currentCase().worldScaleFactor : 1.0;
    if (m_rawMesh) {
        auto scaled = std::make_shared<SceneMesh>(*m_rawMesh);
        SceneLoader::scaleMesh(*scaled, s);
        m_view->setSceneMesh(scaled);
        m_world.build(m_rawTris);
        if (s != 1.0) m_world.rescale(s);
        m_nav.build(m_world);
        m_view->setSceneBounds(m_world.bounds());
    } else {
        // No reconstruction yet: a 20 m ground plane keeps tools usable.
        std::vector<Triangle> ground{{{-10, 0, -10}, {10, 0, -10}, {10, 0, 10}}, {{-10, 0, -10}, {10, 0, 10}, {-10, 0, 10}}};
        m_world.build(ground);
        m_nav.clear();
        m_view->setSceneMesh(nullptr);
        m_view->setSceneBounds({});
    }
    m_am.setRouter(m_nav.ready() ? &m_nav : nullptr);
    updateActorVisuals();
    updateHud();
}

// ---------------------------------------------------------------- entities

void MainWindow::reloadMarkers() {
    m_markers = m_cm.isOpen() ? m_training.visibleMarkers() : std::vector<MarkerRecord>{};
    m_view->setMarkers(m_markers, m_selMarker);
}

void MainWindow::reloadMeasurements() {
    std::vector<MeasurementVisual> vis;
    if (m_cm.isOpen())
        for (const auto& m : m_training.visibleMeasurements()) {
            MeasurementVisual v{m, std::nullopt, m.measurementId == m_selMeasurement};
            if (m.type == MeasurementType::Trajectory) v.trajectory = TrajectoryTool::analyze(m.start, m.end, m.coneAngleDeg, &m_world);
            vis.push_back(std::move(v));
        }
    m_view->setMeasurements(std::move(vis));
    if (!m_selMeasurement.isEmpty())
        for (const auto& m : m_cm.db().measurements(m_cm.currentCase().caseId))
            if (m.measurementId == m_selMeasurement) m_props->showMeasurement(m.measurementId, measurementAnalysisText(m));
}

void MainWindow::reloadActors() {
    if (!m_cm.isOpen()) return;
    auto actors = m_cm.db().actors(m_cm.currentCase().caseId);
    m_am.setActors(actors);
    for (const auto& a : actors) m_am.setKeyframes(a.actorId, m_training.visibleKeyframes(a.actorId));
    const double last = m_am.lastKeyframeTime();
    if (last + 2.0 > m_tl.duration()) m_tl.setDuration(std::ceil(last + 5.0));
    updateActorVisuals();
    m_timeline->refresh();
}

void MainWindow::updateActorVisuals() {
    std::vector<ActorVisual> vis;
    const double t = m_tl.time();
    for (const auto& a : m_am.actors()) {
        auto sk = m_am.skeletonAt(a.actorId, t);
        if (!sk) continue;
        auto pose = m_am.evaluate(a.actorId, t);
        vis.push_back({a.actorId, a.name, QColor(a.colorHex), *sk, a.actorId == m_selActor, pose ? pose->action : ""});
    }
    m_view->setActors(std::move(vis));
    if (!m_selActor.isEmpty() && m_view->camera().mode() != CameraMode::ActorPOV) {
        // Path preview for the selected actor's keyframes.
        std::vector<Vec3> path;
        const auto& kfs = m_am.keyframes(m_selActor);
        for (size_t i = 0; i + 1 < kfs.size(); ++i) {
            const auto& seg = m_am.segmentPath(m_selActor, i);
            path.insert(path.end(), seg.begin(), seg.end());
        }
        m_view->setPathPreview(path);
    } else {
        m_view->setPathPreview({});
    }
}

void MainWindow::updateLighting() {
    if (!m_cm.isOpen()) return;
    const auto& c = m_cm.currentCase();
    const QDateTime when = QDateTime::fromString(c.incidentDatetime, Qt::ISODate);
    if (!when.isValid() || !c.gpsLat || !c.gpsLon) {
        m_props->setLightingReadout("Set the incident date/time and GPS location to compute sun and moon positions.");
        m_view->setLighting(std::nullopt);
        return;
    }
    // The timeline plays forward from the incident time.
    const auto L = LightingSystem::compute(when.addMSecs(qint64(m_tl.time() * 1000)), *c.gpsLat, *c.gpsLon,
                                           m_props->sceneNorthYaw());
    m_props->setLightingReadout(QString("Sun: azimuth %1°, elevation %2° (%3)\nMoon: azimuth %4°, elevation %5°, %6% illuminated")
                                    .arg(L.sun.azimuthDeg, 0, 'f', 1)
                                    .arg(L.sun.elevationDeg, 0, 'f', 1)
                                    .arg(L.period)
                                    .arg(L.moon.azimuthDeg, 0, 'f', 1)
                                    .arg(L.moon.elevationDeg, 0, 'f', 1)
                                    .arg(qRound(L.moonIllumination * 100)));
    m_view->setLighting(m_props->incidentLighting() ? std::optional<LightingState>(L) : std::nullopt);
}

// ---------------------------------------------------------------- selection

void MainWindow::clearSelection() {
    m_selMarker.clear();
    m_selMeasurement.clear();
    m_selActor.clear();
    m_selKeyframe.clear();
    m_view->setMarkers(m_markers, {});
    m_timeline->view()->setSelection({}, {});
    m_trainingDock->setSelection({}, {});
    reloadMeasurements();
    updateActorVisuals();
}

void MainWindow::selectMarker(const QString& id) {
    clearSelection();
    m_selMarker = id;
    m_view->setMarkers(m_markers, id);
    m_props->showMarker(id);
    m_trainingDock->setSelection(id, {});
}

void MainWindow::selectMeasurement(const QString& id) {
    clearSelection();
    m_selMeasurement = id;
    reloadMeasurements();
    m_trainingDock->setSelection({}, id);
}

void MainWindow::selectActor(const QString& id) {
    if (m_selActor == id) return;
    clearSelection();
    m_selActor = id;
    m_props->showActor(id);
    m_timeline->view()->setSelection(id, {});
    updateActorVisuals();
}

QString MainWindow::measurementAnalysisText(const MeasurementRecord& m) const {
    const auto r = MeasurementTool::measure(m.start, m.end);
    if (m.type == MeasurementType::Ruler)
        return QString("Distance: %1 cm (%2 in)\nHorizontal ΔXZ: %3 cm (%4 in)\nVertical ΔY: %5 cm (%6 in)")
            .arg(r.distanceCm, 0, 'f', 1).arg(r.distanceIn, 0, 'f', 2)
            .arg(r.horizontalCm, 0, 'f', 1).arg(r.horizontalIn, 0, 'f', 2)
            .arg(r.verticalCm, 0, 'f', 1).arg(r.verticalIn, 0, 'f', 2);
    const auto t = TrajectoryTool::analyze(m.start, m.end, m.coneAngleDeg, &m_world);
    QString s = QString("Direction of travel: azimuth %1°, elevation %2°\nEntry→exit segment: %3 cm\n")
                    .arg(t.azimuthDeg, 0, 'f', 1).arg(t.elevationDeg, 0, 'f', 1).arg(r.distanceCm, 0, 'f', 1);
    if (t.backwardHit)
        s += QString("Back-projection meets surface %1 m before entry at (%2, %3, %4)\nCone radius there: ±%5 cm\n")
                 .arg(t.backwardHit->t, 0, 'f', 2).arg(t.backwardHit->point.x, 0, 'f', 2)
                 .arg(t.backwardHit->point.y, 0, 'f', 2).arg(t.backwardHit->point.z, 0, 'f', 2)
                 .arg(t.coneRadiusAtBackwardHitM * 100, 0, 'f', 1);
    if (t.originZoneAreaM2 > 0) s += QString("Possible origin zone area: %1 m²\n").arg(t.originZoneAreaM2, 0, 'f', 3);
    if (t.forwardHit) s += QString("Forward projection meets surface %1 m beyond exit\n").arg(t.forwardHit->t, 0, 'f', 2);
    return s;
}

// ---------------------------------------------------------------- tools

QString MainWindow::toolHint() const {
    switch (m_tool) {
    case Tool::Select: return "Select: click a placard, measurement end or actor";
    case Tool::Calibrate: return m_pending.empty() ? "Calibrate: click the FIRST point of a known distance"
                                                   : "Calibrate: click the SECOND point";
    case Tool::Pin: return "Pin Evidence: click any surface to place the next placard";
    case Tool::Ruler: return m_pending.empty() ? "Laser Ruler: click point A" : "Laser Ruler: click point B";
    case Tool::Trajectory: return m_pending.empty() ? "Trajectory: click the ENTRY point (e.g. first bullet hole)"
                                                    : "Trajectory: click the EXIT point";
    case Tool::SpawnActor: return "Spawn Actor: click the floor where the mannequin stands";
    case Tool::PlaceKeyframe: return "Keyframe: click the floor to key the actor's position at the playhead";
    case Tool::IkTarget: return "Pose hand: click the surface the hand should touch";
    }
    return {};
}

void MainWindow::setTool(Tool t) {
    m_tool = t;
    m_pending.clear();
    m_view->setPendingPoints({});
    if (auto it = m_toolActions.find(t); it != m_toolActions.end()) it->second->setChecked(true);
    else m_toolActions[Tool::Select]->setChecked(false);
    m_view->setCursor(t == Tool::Select ? Qt::ArrowCursor : Qt::CrossCursor);
    updateHud();
}

void MainWindow::setCameraMode(CameraMode m) {
    m_view->camera().setMode(m);
    m_camActions[m]->setChecked(true);
    if (m == CameraMode::TopDownOrtho || m == CameraMode::Orbit) m_view->frameScene();
    if (m == CameraMode::FreeFly) {
        const auto& cam = m_view->camera();
        Q_UNUSED(cam);
    }
    updateActorVisuals();
    updateHud();
}

void MainWindow::updateHud() {
    QString scale = "Scale: —";
    QString mode = "No case open";
    if (m_cm.isOpen()) {
        const double s = m_cm.currentCase().worldScaleFactor;
        scale = !m_cm.isScaleCalibrated() ? QString("Scale: ×%1 (NOT calibrated — use Calibrate Scale)").arg(s, 0, 'g', 6)
                                          : QString("Scale: ×%1 (calibrated, metres)").arg(s, 0, 'g', 6);
        mode = (m_cm.isForensic() ? "FORENSIC · " : "TRAINING · ") + m_cm.currentCase().title;
    }
    m_view->setHud(toolHint(), TimelineEngine::format(m_tl.time()), scale, mode);
}

void MainWindow::onSurfaceClicked(const Ray& ray, Qt::KeyboardModifiers) {
    if (!m_cm.isOpen()) return;
    const QString cid = m_cm.currentCase().caseId;
    if (m_tool == Tool::Select) {
        const int mi = EvidencePinTool::pickMarker(m_markers, ray, 0.12);
        if (mi >= 0) return selectMarker(m_markers[mi].markerId);
        // Actors: nearest bone within 15 cm of the ray.
        double best = 1e9;
        QString bestActor;
        for (const auto& a : m_am.actors()) {
            auto sk = m_am.skeletonAt(a.actorId, m_tl.time());
            if (!sk) continue;
            for (const auto& j : sk->joints) {
                const double t = dot(j - ray.origin, ray.dir);
                const double d = length(ray.origin + ray.dir * t - j);
                if (t > 0 && d < 0.15 && t < best) {
                    best = t;
                    bestActor = a.actorId;
                }
            }
        }
        if (!bestActor.isEmpty()) return selectActor(bestActor);
        for (const auto& m : m_training.visibleMeasurements())
            for (const Vec3& p : {m.start, m.end}) {
                const double t = dot(p - ray.origin, ray.dir);
                if (t > 0 && length(ray.origin + ray.dir * t - p) < 0.06) return selectMeasurement(m.measurementId);
            }
        clearSelection();
        m_props->showCase();
        return;
    }
    const auto hit = m_world.castRay(ray);
    if (!hit) {
        status("No surface under the cursor");
        return;
    }
    switch (m_tool) {
    case Tool::Pin: {
        MarkerRecord m;
        m.markerId = newId();
        m.caseId = cid;
        m.markerNumber = m_cm.db().nextMarkerNumber(cid);
        m.label = EvidencePinTool::placardLabel(m.markerNumber);
        m.pos = hit->point;
        m.normal = hit->normal;
        m.layerId = m_training.activeLayerId();
        m_cm.saveMarker(m, true);
        selectMarker(m.markerId);
        status(QString("Placed placard %1 at (%2, %3, %4)").arg(m.label).arg(m.pos.x, 0, 'f', 3).arg(m.pos.y, 0, 'f', 3).arg(m.pos.z, 0, 'f', 3));
        break;
    }
    case Tool::Calibrate:
    case Tool::Ruler:
    case Tool::Trajectory: {
        m_pending.push_back(hit->point);
        m_view->setPendingPoints(m_pending);
        if (m_pending.size() < 2) break;
        const Vec3 a = m_pending[0], b = m_pending[1];
        m_pending.clear();
        m_view->setPendingPoints({});
        if (m_tool == Tool::Calibrate) {
            CalibrationDialog dlg(length(b - a), this);
            if (dlg.exec() == QDialog::Accepted) {
                auto res = ScaleCalibrator::calibrate(a, b, m_cm.currentCase().worldScaleFactor, dlg.value(), dlg.unit());
                if (res) {
                    m_cm.setWorldScale(res->newScaleFactor,
                                       {{"point_a", QJsonArray{a.x, a.y, a.z}},
                                        {"point_b", QJsonArray{b.x, b.y, b.z}},
                                        {"known_value", dlg.value()},
                                        {"known_unit", int(dlg.unit())},
                                        {"raw_mesh_distance", res->rawMeshDistance}});
                    status(QString("Scale calibrated: factor %1").arg(res->newScaleFactor, 0, 'g', 8));
                }
            }
            setTool(Tool::Select);
        } else {
            MeasurementRecord m;
            m.measurementId = newId();
            m.caseId = cid;
            m.type = m_tool == Tool::Ruler ? MeasurementType::Ruler : MeasurementType::Trajectory;
            m.start = a;
            m.end = b;
            m.coneAngleDeg = m.type == MeasurementType::Trajectory ? 2.5 : 0.0;
            m.distanceCm = MeasurementTool::measure(a, b).distanceCm;
            m.layerId = m_training.activeLayerId();
            const int n = int(m_cm.db().measurements(cid).size()) + 1;
            m.label = (m.type == MeasurementType::Ruler ? "R" : "T") + QString::number(n);
            m_cm.saveMeasurement(m, true);
            m_selMeasurement = m.measurementId;
            reloadMeasurements();
            status(m.type == MeasurementType::Ruler ? MeasurementTool::formatReading(MeasurementTool::measure(a, b))
                                                    : "Trajectory created; adjust the error cone in Properties");
        }
        break;
    }
    case Tool::SpawnActor: {
        int n = int(m_am.actors().size());
        const QString suggested = QString("Suspect %1").arg(QChar('A' + (n % 26)));
        ActorDialog dlg(suggested, this);
        if (dlg.exec() != QDialog::Accepted) break;
        ActorRecord a{newId(), cid, dlg.name(), dlg.role(), dlg.heightCm(), ActorManager::defaultColorForRole(dlg.role())};
        m_cm.saveActor(a, true);
        KeyframeRecord k{newId(), a.actorId, m_tl.time(), hit->point, 0.0, "IDLE", {}, {}, false,
                         m_training.activeHypothesisId()};
        m_cm.saveKeyframe(k, true);
        selectActor(a.actorId);
        setTool(Tool::Select);
        break;
    }
    case Tool::PlaceKeyframe:
        if (hit->normal.y < 0.7) {
            status("Click a floor-like (upward-facing) surface");
            break;
        }
        upsertKeyframeAtPlayhead(m_toolActor, &hit->point, m_props->currentAction());
        break;
    case Tool::IkTarget:
        upsertKeyframeAtPlayhead(m_toolActor, nullptr, {}, std::make_pair(m_ikHand, hit->point));
        setTool(Tool::Select);
        break;
    default: break;
    }
    updateHud();
}

void MainWindow::upsertKeyframeAtPlayhead(const QString& actorId, const Vec3* pos, const QString& action,
                                          const std::optional<std::pair<QString, Vec3>>& ik, bool clearIk) {
    if (actorId.isEmpty()) return;
    const double t = TimelineEngine::quantize(m_tl.time());
    auto pose = m_am.evaluate(actorId, t);
    KeyframeRecord k;
    bool created = true;
    for (const auto& existing : m_am.keyframes(actorId))
        if (std::abs(existing.timestampSec - t) < 0.05) {
            k = existing;
            created = false;
        }
    if (created) {
        k.keyframeId = newId();
        k.actorId = actorId;
        k.timestampSec = t;
        k.pos = pose ? pose->position : Vec3{};
        k.yawDeg = pose ? pose->yawDeg : 0;
        k.actionState = pose ? pose->action : "IDLE";
        k.hypothesisId = m_training.activeHypothesisId();
    }
    if (pos) {
        const Vec3 from = pose ? pose->position : *pos;
        const Vec3 d = *pos - from;
        if (std::hypot(d.x, d.z) > 0.1) k.yawDeg = radToDeg(std::atan2(d.x, -d.z));
        k.pos = *pos;
    }
    if (!action.isEmpty()) k.actionState = action;
    IkTargets targets = IkTargets::fromJson(k.ikTargetsJson);
    if (clearIk) targets = {};
    if (ik) (ik->first == "left_hand" ? targets.leftHand : targets.rightHand) = ik->second;
    k.ikTargetsJson = targets.toJson();
    k.draft = false;
    m_cm.saveKeyframe(k, created);
    status(QString("%1 keyframe at %2").arg(created ? "Added" : "Updated", TimelineEngine::format(t)));
}

// ---------------------------------------------------------------- narrative → timeline

QJsonArray MainWindow::landmarks() const {
    QJsonArray out;
    for (const auto& m : m_markers) {
        const QJsonArray pos{m.pos.x, m.pos.y, m.pos.z};
        out.append(QJsonObject{{"name", m.label}, {"pos", pos}});
        const QString note = m.notes.section('\n', 0, 0).trimmed();
        if (!note.isEmpty() && note.size() < 60) out.append(QJsonObject{{"name", note}, {"pos", pos}});
    }
    if (!m_sceneDir.isEmpty()) {
        QFile f(m_sceneDir + "/landmarks.json");
        if (f.open(QIODevice::ReadOnly)) {
            const double s = m_cm.currentCase().worldScaleFactor;
            for (const auto& v : QJsonDocument::fromJson(f.readAll()).array()) {
                QJsonObject o = v.toObject();
                const QJsonArray p = o.value("pos").toArray();
                o["pos"] = QJsonArray{p[0].toDouble() * s, p[1].toDouble() * s, p[2].toDouble() * s};
                out.append(o);
            }
        }
    }
    return out;
}

void MainWindow::generateTimeline(const QString& text) {
    if (!m_cm.isOpen() || text.trimmed().isEmpty()) return;
    QJsonArray actorNames;
    for (const auto& a : m_am.actors()) actorNames.append(a.name);
    m_props->setNarrativeStatus("Parsing narrative locally…", true);
    m_worker.call("parse_narrative",
                  {{"narrative_text", text}, {"actors", actorNames}, {"landmarks", landmarks()}, {"start_time_sec", 0.0}},
                  [this, text](const QJsonValue& r, const QJsonObject& e) {
                      if (!e.isEmpty()) {
                          m_props->setNarrativeStatus("Parser error: " + e.value("message").toString(), false);
                          return;
                      }
                      const QJsonObject res = r.toObject();
                      const QString cid = m_cm.currentCase().caseId;
                      std::map<QString, QString> idByName;
                      for (const auto& a : m_am.actors()) idByName[a.name] = a.actorId;
                      for (const auto& v : res.value("actors_detected").toArray()) {
                          const QString name = v.toString();
                          if (idByName.count(name)) continue;
                          const QString lower = name.toLower();
                          const ActorRole role = lower.startsWith("victim")    ? ActorRole::Victim
                                                 : lower.startsWith("witness") ? ActorRole::Witness
                                                 : lower.startsWith("suspect") ? ActorRole::Suspect
                                                                               : ActorRole::Officer;
                          ActorRecord a{newId(), cid, name, role, 175.0, ActorManager::defaultColorForRole(role)};
                          m_cm.saveActor(a, true);
                          idByName[name] = a.actorId;
                      }
                      int n = 0;
                      for (const auto& v : res.value("keyframes").toArray()) {
                          const QJsonObject o = v.toObject();
                          auto it = idByName.find(o.value("actor").toString());
                          if (it == idByName.end()) continue;
                          const QJsonArray p = o.value("pos").toArray();
                          Vec3 pos{p[0].toDouble(), p[1].toDouble(), p[2].toDouble()};
                          if (m_nav.ready()) pos = m_nav.nearestWalkablePoint(pos); // stand beside furniture, on the floor
                          KeyframeRecord k{newId(), it->second, o.value("timestamp_sec").toDouble(), pos,
                                           o.value("yaw_deg").toDouble(0.0), o.value("action_state").toString("IDLE"),
                                           {}, "Narrative: " + o.value("source_text").toString(), true,
                                           m_training.activeHypothesisId()};
                          m_cm.saveKeyframe(k, true);
                          ++n;
                      }
                      m_cm.audit("NARRATIVE_PARSED", {{"backend", res.value("backend")}, {"keyframes", n},
                                                      {"narrative_sha256", QString(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex())}});
                      QString msg = QString("Inserted %1 DRAFT keyframe(s) via %2 parser. Review and approve them per actor.")
                                        .arg(n).arg(res.value("backend").toString());
                      for (const auto& w : res.value("warnings").toArray()) msg += "\n⚠ " + w.toString();
                      m_props->setNarrativeStatus(msg, false);
                  });
}

// ---------------------------------------------------------------- report

void MainWindow::exportPdfInteractive() {
    const QString path = QFileDialog::getSaveFileName(this, "Export PDF dossier",
                                                      QDir(m_cm.caseRoot()).absoluteFilePath(
                                                          CaseManager::sanitizeFolderName(m_cm.currentCase().title) + "_dossier.pdf"),
                                                      "PDF (*.pdf)");
    if (path.isEmpty()) return;
    if (exportReport(path)) status("Exported " + path);
}

bool MainWindow::exportReport(const QString& path) {
    if (!m_cm.isOpen()) return false;
    ReportData d;
    d.caseInfo = m_cm.currentCase();
    d.preparedBy = m_cm.operatorName();
    d.generatedAt = QDateTime::currentDateTime().toString(Qt::ISODate);
    d.encrypted = m_cm.db().isEncrypted();
    d.scaleCalibrated = m_cm.isScaleCalibrated();
    d.auditChainIntact = m_cm.db().verifyAuditChain(d.caseInfo.caseId) < 0;
    d.auditEntries = int(m_cm.db().auditLog(d.caseInfo.caseId).size());
    const auto verification = m_cm.verifyAllEvidence();
    m_evidence->setVerification(verification);
    d.evidence = m_cm.db().evidence(d.caseInfo.caseId);
    for (const auto& e : d.evidence) {
        VerifyStatus st = VerifyStatus::Missing;
        for (const auto& v : verification)
            if (v.fileId == e.fileId) st = v.status;
        d.evidenceStatus.push_back(st);
    }
    d.markers = m_markers;
    d.measurements = m_training.visibleMeasurements();
    if (!m_cm.isForensic()) {
        for (const auto& h : m_training.hypotheses())
            if (h.hypothesisId == m_training.activeHypothesisId()) d.hypothesisName = h.name;
        if (m_training.role() == TrainingRole::Instructor) {
            for (const auto& l : m_training.layers())
                if (l.role == TrainingRole::Student) d.grades.push_back(m_training.grade(l.layerId));
            d.hiddenClues = int(m_training.clues().size());
        } else if (auto l = m_training.layer(m_training.activeLayerId())) {
            d.studentName = l->ownerName;
        }
    }
    d.actors = m_am.actors();
    for (const auto& a : d.actors)
        for (const auto& k : m_am.keyframes(a.actorId))
            d.timeline.push_back({k.timestampSec, a.name, k.actionState, k.pos, k.draft, k.notes});
    std::sort(d.timeline.begin(), d.timeline.end(), [](const auto& x, const auto& y) { return x.timeSec < y.timeSec; });
    const auto savedMode = m_view->camera().mode();
    d.perspectiveView = m_view->capture(savedMode == CameraMode::TopDownOrtho ? CameraMode::Orbit : savedMode, {});
    d.floorPlanView = m_view->capture(CameraMode::TopDownOrtho, {});
    setCameraMode(savedMode);
    const QDateTime when = QDateTime::fromString(d.caseInfo.incidentDatetime, Qt::ISODate);
    if (when.isValid() && d.caseInfo.gpsLat && d.caseInfo.gpsLon) {
        const auto L = LightingSystem::compute(when, *d.caseInfo.gpsLat, *d.caseInfo.gpsLon);
        d.lightingSummary = QString("Sun az %1°, el %2° (%3); moon el %4°, %5% illuminated")
                                .arg(L.sun.azimuthDeg, 0, 'f', 1).arg(L.sun.elevationDeg, 0, 'f', 1).arg(L.period)
                                .arg(L.moon.elevationDeg, 0, 'f', 1).arg(qRound(L.moonIllumination * 100));
    }
    QString err;
    if (!ReportExporter::exportPdf(d, path, &err)) {
        QMessageBox::warning(this, "Export failed", err);
        return false;
    }
    m_cm.audit("REPORT_EXPORTED", {{"path", path}, {"sha256", CryptoVault::sha256File(path).value_or("")}});
    return true;
}

void MainWindow::status(const QString& msg) { statusBar()->showMessage(msg, 8000); }

} // namespace veritas
