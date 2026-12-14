#pragma once
// Dockable CAD-style main window (PRD §6) and the glue between case data,
// forensic tools, simulation and the viewport.
#include "core/CaseManager.h"
#include "core/IPCWorkerClient.h"
#include "simulation/ActorManager.h"
#include "simulation/NavMeshRouter.h"
#include "simulation/TimelineEngine.h"
#include "training/TrainingManager.h"
#include "viewport/CollisionWorld.h"
#include "viewport/Mesh.h"
#include "viewport/ViewportWidget.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <memory>

class QActionGroup;
class QLabel;
class QAction;

namespace veritas {

class EvidenceDock;
class PropertiesDock;
class TimelineDock;
class TrainingDock;

enum class Tool { Select, Calibrate, Pin, Ruler, Trajectory, SpawnActor, PlaceKeyframe, IkTarget };

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    // Programmatic entry points (also used by command-line automation).
    bool openCaseFolder(const QString& folder, const QString& passphrase, const QString& operatorName);
    bool createCaseAt(const QString& parentDir, const QString& title, CaseMode mode, const QString& passphrase,
                      const QString& operatorName);
    void loadDemoSceneBlocking();
    bool exportReport(const QString& path);
    CaseManager& caseManager() { return m_cm; }
    ViewportWidget* viewport() { return m_view; }
    TimelineEngine& timeline() { return m_tl; }
    const ActorManager& actors() const { return m_am; }
    TrainingManager& training() { return m_training; }
    TrainingDock* trainingDock() { return m_trainingDock; }
    void generateTimeline(const QString& text);
    void setCameraMode(CameraMode m);
    void selectActor(const QString& id);

protected:
    void closeEvent(QCloseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    void buildUi();
    void buildToolbar();
    void newCase();
    void openCase();
    void saveCase();
    void importMeshFile();
    void reconstruct();
    void exportPdfInteractive();

    void onCaseOpened();
    void onCaseClosed();
    void loadScene();
    void applySceneScale();
    void reloadMarkers();
    void reloadMeasurements();
    void reloadActors();
    void updateActorVisuals();
    void updateLighting();
    void updateHud();
    void setTool(Tool t);
    void clearSelection();
    void selectMarker(const QString& id);
    void selectMeasurement(const QString& id);
    void updateModeBadge();

    void onSurfaceClicked(const Ray& ray, Qt::KeyboardModifiers mods);
    void upsertKeyframeAtPlayhead(const QString& actorId, const Vec3* pos, const QString& action,
                                  const std::optional<std::pair<QString, Vec3>>& ikTarget = std::nullopt,
                                  bool clearIk = false);
    QJsonArray landmarks() const;
    QString measurementAnalysisText(const MeasurementRecord& m) const;
    QString toolHint() const;
    void status(const QString& msg);

    CaseManager m_cm;
    TrainingManager m_training{m_cm}; // declared after m_cm: its caseOpened slot runs first
    IPCWorkerClient m_worker;
    TimelineEngine m_tl;
    ActorManager m_am;
    NavMeshRouter m_nav;
    CollisionWorld m_world;
    std::shared_ptr<SceneMesh> m_rawMesh;
    std::vector<Triangle> m_rawTris;
    QString m_sceneDir;

    ViewportWidget* m_view = nullptr;
    EvidenceDock* m_evidence = nullptr;
    PropertiesDock* m_props = nullptr;
    TimelineDock* m_timeline = nullptr;
    TrainingDock* m_trainingDock = nullptr;
    QLabel* m_modeBadge = nullptr;
    QActionGroup* m_toolGroup = nullptr;
    QActionGroup* m_camGroup = nullptr;
    std::map<Tool, QAction*> m_toolActions;
    std::map<CameraMode, QAction*> m_camActions;
    QList<QAction*> m_caseActions;

    Tool m_tool = Tool::Select;
    std::vector<Vec3> m_pending;
    QString m_toolActor;
    QString m_ikHand;
    QString m_selMarker, m_selMeasurement, m_selActor, m_selKeyframe;
    std::vector<MarkerRecord> m_markers;
    QElapsedTimer m_clock;
};

} // namespace veritas
