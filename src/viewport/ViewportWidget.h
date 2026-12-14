#pragma once
// Hardware-accelerated 3D viewport (OpenGL 3.3 core via QOpenGLWidget).
// Renders the reconstructed scene, evidence placards, measurements,
// trajectory error cones and articulated mannequins, plus a HUD overlay.
// Rendering is isolated here so it can be swapped for an OGRE-Next
// RenderWindow without touching tools, simulation or UI code.
#include "core/Records.h"
#include "forensics/TrajectoryTool.h"
#include "simulation/AnimationSystem.h"
#include "viewport/CameraController.h"
#include "viewport/LightingSystem.h"
#include "viewport/Mesh.h"

#include <QColor>
#include <QElapsedTimer>
#include <QOpenGLBuffer>
#include <QOpenGLExtraFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLTexture>
#include <QOpenGLVertexArrayObject>
#include <QOpenGLWidget>
#include <QSet>
#include <memory>

namespace veritas {

struct ActorVisual {
    QString actorId;
    QString name;
    QColor color;
    Skeleton skeleton;
    bool selected = false;
    QString action;
};

struct MeasurementVisual {
    MeasurementRecord record;
    std::optional<TrajectoryAnalysis> trajectory;
    bool selected = false;
};

class ViewportWidget : public QOpenGLWidget, protected QOpenGLExtraFunctions {
    Q_OBJECT
public:
    explicit ViewportWidget(QWidget* parent = nullptr);
    ~ViewportWidget() override;

    CameraController& camera() { return m_cam; }

    void setSceneMesh(std::shared_ptr<const SceneMesh> mesh); // uploads on next paint
    void setSceneBounds(const Aabb& b) { m_bounds = b; }
    void frameScene();
    void setMarkers(std::vector<MarkerRecord> markers, const QString& selectedId);
    void setMeasurements(std::vector<MeasurementVisual> ms);
    void setActors(std::vector<ActorVisual> actors);
    void setPendingPoints(std::vector<Vec3> pts) { m_pending = std::move(pts); update(); }
    void setPathPreview(std::vector<Vec3> pts) { m_pathPreview = std::move(pts); update(); }
    void setLighting(std::optional<LightingState> incident) { m_incident = incident; update(); }
    void setHud(const QString& toolHint, const QString& clock, const QString& scaleText, const QString& modeBadge);
    void setPovActor(const QString& actorId) { m_povActor = actorId; }
    void setSectionCut(bool on) { m_sectionCut = on; update(); }
    bool sectionCut() const { return m_sectionCut; }
    QString povActor() const { return m_povActor; }

    // Renders the current scene from the given camera mode into an image.
    QImage capture(CameraMode mode, const QSize& size);

signals:
    void surfaceClicked(const veritas::Ray& ray, Qt::KeyboardModifiers mods);
    void hoverRay(const veritas::Ray& ray);
    void cameraModeChanged(veritas::CameraMode mode);

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void keyReleaseEvent(QKeyEvent* e) override;

private:
    struct GpuPart {
        std::unique_ptr<QOpenGLVertexArrayObject> vao;
        QOpenGLBuffer vbo{QOpenGLBuffer::VertexBuffer};
        QOpenGLBuffer ibo{QOpenGLBuffer::IndexBuffer};
        int indexCount = 0;
        QVector3D color;
        std::unique_ptr<QOpenGLTexture> texture;
    };
    struct DynVertex {
        float px, py, pz, nx, ny, nz, r, g, b, a;
    };

    void uploadScene();
    void drawDynamic(const std::vector<DynVertex>& tris, bool blend);
    void drawLines(const std::vector<DynVertex>& lines);
    void buildOverlayGeometry(std::vector<DynVertex>& opaque, std::vector<DynVertex>& transparent,
                              std::vector<DynVertex>& lines);
    void paintHud(QPainter& p);
    void tickFly();

    static void addPrism(std::vector<DynVertex>& out, const Vec3& a, const Vec3& b, double r, const QColor& c,
                         int sides = 8);
    static void addSphere(std::vector<DynVertex>& out, const Vec3& c, double r, const QColor& col);
    static void addCone(std::vector<DynVertex>& out, const Vec3& apex, const Vec3& axis, double len, double halfDeg,
                        const QColor& c);
    static void addLine(std::vector<DynVertex>& out, const Vec3& a, const Vec3& b, const QColor& c);

    CameraController m_cam;
    std::shared_ptr<const SceneMesh> m_mesh;
    bool m_meshDirty = false;
    std::vector<std::unique_ptr<GpuPart>> m_parts;
    Aabb m_bounds;

    std::unique_ptr<QOpenGLShaderProgram> m_lit;
    std::unique_ptr<QOpenGLShaderProgram> m_line;
    QOpenGLVertexArrayObject m_dynVao;
    QOpenGLBuffer m_dynVbo{QOpenGLBuffer::VertexBuffer};
    std::unique_ptr<QOpenGLShaderProgram> m_hudProg;
    QOpenGLVertexArrayObject m_hudVao;
    QOpenGLBuffer m_hudVbo{QOpenGLBuffer::VertexBuffer};

    std::vector<MarkerRecord> m_markers;
    QString m_selectedMarker;
    std::vector<MeasurementVisual> m_measurements;
    std::vector<ActorVisual> m_actors;
    std::vector<Vec3> m_pending;
    std::vector<Vec3> m_pathPreview;
    std::optional<LightingState> m_incident;
    QString m_povActor;
    QString m_hudTool, m_hudClock, m_hudScale, m_hudMode;

    QPoint m_lastMouse;
    QPoint m_pressPos;
    Qt::MouseButtons m_buttons;
    QSet<int> m_keys;
    QElapsedTimer m_flyClock;
    bool m_glReady = false;
    bool m_sectionCut = true;
    bool m_capturing = false;
};

} // namespace veritas
