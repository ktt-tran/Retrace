#include "viewport/ViewportWidget.h"
#include "forensics/MeasurementTool.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QWheelEvent>

namespace veritas {

namespace {
const char* kLitVs = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec2 aUv;
layout(location=3) in vec4 aColor;
uniform mat4 uMvp;
out vec3 vNormal; out vec2 vUv; out vec4 vColor; out vec3 vPos;
void main(){ vNormal=aNormal; vUv=aUv; vColor=aColor; vPos=aPos; gl_Position=uMvp*vec4(aPos,1.0); }
)";
const char* kLitFs = R"(#version 330 core
in vec3 vNormal; in vec2 vUv; in vec4 vColor; in vec3 vPos;
uniform vec3 uBaseColor; uniform bool uUseTex; uniform sampler2D uTex;
uniform vec3 uLightDir; uniform float uLightI; uniform vec3 uLightColor;
uniform float uAmbient; uniform vec3 uEye; uniform float uHeadlight; uniform float uClipY;
out vec4 frag;
void main(){
  if(vPos.y > uClipY) discard;
  vec3 n = normalize(vNormal);
  if(!gl_FrontFacing) n = -n;
  vec4 albedo = vec4(uBaseColor,1.0) * vColor;
  if(uUseTex) albedo *= texture(uTex, vUv);
  float d = max(dot(n, normalize(uLightDir)), 0.0) * uLightI;
  vec3 toEye = normalize(uEye - vPos);
  float h = max(dot(n, toEye), 0.0) * uHeadlight;
  float hemi = 0.5 + 0.5*n.y;
  vec3 c = albedo.rgb * (uAmbient*(0.6+0.4*hemi) + d*uLightColor + h);
  frag = vec4(c, albedo.a);
}
)";
const char* kLineVs = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=3) in vec4 aColor;
uniform mat4 uMvp; out vec4 vColor;
void main(){ vColor=aColor; gl_Position=uMvp*vec4(aPos,1.0); }
)";
const char* kLineFs = R"(#version 330 core
in vec4 vColor; out vec4 frag; void main(){ frag=vColor; }
)";
const char* kHudVs = R"(#version 330 core
layout(location=0) in vec2 aPos; out vec2 vUv;
void main(){ vUv = aPos*0.5+0.5; gl_Position = vec4(aPos,0.0,1.0); }
)";
const char* kHudFs = R"(#version 330 core
in vec2 vUv; uniform sampler2D uTex; out vec4 frag; void main(){ frag = texture(uTex, vUv); }
)";

QVector3D qv(const Vec3& v) { return {float(v.x), float(v.y), float(v.z)}; }
} // namespace

ViewportWidget::ViewportWidget(QWidget* parent) : QOpenGLWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setMinimumSize(320, 240);
    auto* flyTimer = new QTimer(this);
    connect(flyTimer, &QTimer::timeout, this, &ViewportWidget::tickFly);
    flyTimer->start(16);
    m_flyClock.start();
}

ViewportWidget::~ViewportWidget() {
    if (!m_glReady) return;
    makeCurrent();
    m_parts.clear();
    m_dynVbo.destroy();
    m_dynVao.destroy();
    m_lit.reset();
    m_line.reset();
    m_hudProg.reset();
    m_hudVbo.destroy();
    m_hudVao.destroy();
    doneCurrent();
}

void ViewportWidget::setSceneMesh(std::shared_ptr<const SceneMesh> mesh) {
    m_mesh = std::move(mesh);
    m_meshDirty = true;
    update();
}

void ViewportWidget::frameScene() {
    Aabb b = m_bounds;
    if (!b.valid()) {
        b.expand({-3, 0, -3});
        b.expand({3, 2, 3});
    }
    m_cam.frame(b);
    update();
}

void ViewportWidget::setMarkers(std::vector<MarkerRecord> markers, const QString& selectedId) {
    m_markers = std::move(markers);
    m_selectedMarker = selectedId;
    update();
}

void ViewportWidget::setMeasurements(std::vector<MeasurementVisual> ms) {
    m_measurements = std::move(ms);
    update();
}

void ViewportWidget::setActors(std::vector<ActorVisual> actors) {
    m_actors = std::move(actors);
    if (m_cam.mode() == CameraMode::ActorPOV) {
        for (const auto& a : m_actors)
            if (a.actorId == m_povActor) {
                const Vec3 d = a.skeleton.lookDir;
                const double yaw = radToDeg(std::atan2(d.x, -d.z));
                const double pitch = radToDeg(std::asin(std::clamp(d.y, -1.0, 1.0)));
                m_cam.setPose(a.skeleton.eye, yaw, pitch);
            }
    }
    update();
}

void ViewportWidget::setHud(const QString& tool, const QString& clock, const QString& scale, const QString& mode) {
    m_hudTool = tool;
    m_hudClock = clock;
    m_hudScale = scale;
    m_hudMode = mode;
    update();
}

// ------------------------------------------------------------------ GL

void ViewportWidget::initializeGL() {
    initializeOpenGLFunctions();
    m_lit = std::make_unique<QOpenGLShaderProgram>();
    m_lit->addShaderFromSourceCode(QOpenGLShader::Vertex, kLitVs);
    m_lit->addShaderFromSourceCode(QOpenGLShader::Fragment, kLitFs);
    m_lit->link();
    m_line = std::make_unique<QOpenGLShaderProgram>();
    m_line->addShaderFromSourceCode(QOpenGLShader::Vertex, kLineVs);
    m_line->addShaderFromSourceCode(QOpenGLShader::Fragment, kLineFs);
    m_line->link();

    m_dynVao.create();
    m_dynVao.bind();
    m_dynVbo.create();
    m_dynVbo.bind();
    m_dynVbo.setUsagePattern(QOpenGLBuffer::StreamDraw);
    const int stride = sizeof(DynVertex);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(3 * sizeof(float)));
    glDisableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(6 * sizeof(float)));
    m_dynVao.release();

    m_hudProg = std::make_unique<QOpenGLShaderProgram>();
    m_hudProg->addShaderFromSourceCode(QOpenGLShader::Vertex, kHudVs);
    m_hudProg->addShaderFromSourceCode(QOpenGLShader::Fragment, kHudFs);
    m_hudProg->link();
    static const float quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    m_hudVao.create();
    m_hudVao.bind();
    m_hudVbo.create();
    m_hudVbo.bind();
    m_hudVbo.allocate(quad, sizeof(quad));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    m_hudVao.release();
    m_glReady = true;
}

void ViewportWidget::resizeGL(int w, int h) { m_cam.setViewportSize(w, h); }

void ViewportWidget::uploadScene() {
    m_parts.clear();
    m_meshDirty = false;
    if (!m_mesh) return;
    for (const SubMesh& sm : m_mesh->parts) {
        auto gp = std::make_unique<GpuPart>();
        gp->vao = std::make_unique<QOpenGLVertexArrayObject>();
        gp->vao->create();
        gp->vao->bind();
        gp->vbo.create();
        gp->vbo.bind();
        gp->vbo.allocate(sm.vertices.data(), int(sm.vertices.size() * sizeof(Vertex)));
        gp->ibo.create();
        gp->ibo.bind();
        gp->ibo.allocate(sm.indices.data(), int(sm.indices.size() * sizeof(uint32_t)));
        const int stride = sizeof(Vertex);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(0));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(3 * sizeof(float)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(6 * sizeof(float)));
        glDisableVertexAttribArray(3);
        gp->vao->release();
        gp->indexCount = int(sm.indices.size());
        gp->color = sm.baseColor;
        if (!sm.texture.isNull()) {
            gp->texture = std::make_unique<QOpenGLTexture>(sm.texture.convertToFormat(QImage::Format_RGBA8888));
            gp->texture->setMinMagFilters(QOpenGLTexture::LinearMipMapLinear, QOpenGLTexture::Linear);
            gp->texture->setWrapMode(QOpenGLTexture::Repeat);
        }
        m_parts.push_back(std::move(gp));
    }
}

void ViewportWidget::paintGL() {
    if (m_meshDirty) uploadScene();
    const bool night = m_incident && m_incident->sun.elevationDeg < -0.833;
    QColor sky = night ? QColor(14, 18, 30) : QColor(38, 44, 54);
    glClearColor(sky.redF(), sky.greenF(), sky.blueF(), 1.f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);

    const QMatrix4x4 mvp = m_cam.projectionMatrix() * m_cam.viewMatrix();
    // Lighting: studio (fixed key light + headlight) or incident (sun/moon from date, time & GPS).
    Vec3 lightDir = normalize(Vec3{0.4, 0.85, 0.3});
    float lightI = 0.75f, ambient = 0.45f, headlight = 0.15f;
    QVector3D lightColor(1, 0.98f, 0.94f);
    if (m_incident) {
        const auto& L = *m_incident;
        if (L.sun.elevationDeg > -0.833) {
            lightDir = L.sunDirection;
            lightI = float(std::clamp(std::sin(degToRad(std::max(L.sun.elevationDeg, 0.0))) * 1.6, 0.15, 0.9));
            ambient = float(0.2 + 0.3 * L.ambientLevel);
            if (L.sun.elevationDeg < 10) lightColor = {1.0f, 0.78f, 0.55f};
        } else {
            lightDir = L.moonDirection;
            lightI = L.moon.elevationDeg > 0 ? float(0.25 * L.moonIllumination) : 0.f;
            lightColor = {0.7f, 0.78f, 1.0f};
            ambient = float(0.06 + 0.14 * L.ambientLevel);
            headlight = 0.08f;
        }
    }

    m_lit->bind();
    m_lit->setUniformValue("uMvp", mvp);
    m_lit->setUniformValue("uLightDir", qv(lightDir));
    m_lit->setUniformValue("uLightI", lightI);
    m_lit->setUniformValue("uLightColor", lightColor);
    m_lit->setUniformValue("uAmbient", ambient);
    m_lit->setUniformValue("uHeadlight", headlight);
    m_lit->setUniformValue("uEye", qv(m_cam.position()));
    m_lit->setUniformValue("uTex", 0);
    // Section cut ("dollhouse" view): hide ceilings/upper walls in overview cameras.
    const bool cut = m_sectionCut && m_bounds.valid() &&
                     (m_cam.mode() == CameraMode::Orbit || m_cam.mode() == CameraMode::TopDownOrtho);
    m_lit->setUniformValue("uClipY", cut ? float(m_bounds.min.y + 0.62 * m_bounds.size().y) : 1e9f);
    for (auto& gp : m_parts) {
        m_lit->setUniformValue("uBaseColor", gp->color);
        m_lit->setUniformValue("uUseTex", gp->texture != nullptr);
        if (gp->texture) gp->texture->bind(0);
        gp->vao->bind();
        glVertexAttrib4f(3, 1.f, 1.f, 1.f, 1.f);
        glDrawElements(GL_TRIANGLES, gp->indexCount, GL_UNSIGNED_INT, nullptr);
        gp->vao->release();
        if (gp->texture) gp->texture->release();
    }

    m_lit->setUniformValue("uClipY", 1e9f);
    std::vector<DynVertex> opaque, transparent, lines;
    buildOverlayGeometry(opaque, transparent, lines);
    m_lit->setUniformValue("uBaseColor", QVector3D(1, 1, 1));
    m_lit->setUniformValue("uUseTex", false);
    m_lit->setUniformValue("uLightI", std::max(lightI, 0.5f));
    m_lit->setUniformValue("uAmbient", std::max(ambient, 0.4f));
    drawDynamic(opaque, false);
    drawDynamic(transparent, true);
    m_lit->release();

    m_line->bind();
    m_line->setUniformValue("uMvp", mvp);
    drawLines(lines);
    m_line->release();

    // HUD: painted with the raster engine into an image, then composited as a
    // textured quad (works on every GL driver and is included in captures).
    const qreal dpr = devicePixelRatioF();
    QImage hud(int(width() * dpr), int(height() * dpr), QImage::Format_RGBA8888_Premultiplied);
    hud.setDevicePixelRatio(dpr);
    hud.fill(Qt::transparent);
    {
        QPainter p(&hud);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::TextAntialiasing);
        paintHud(p);
    }
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    QOpenGLTexture tex(hud.mirrored(), QOpenGLTexture::DontGenerateMipMaps);
    tex.setMinMagFilters(QOpenGLTexture::Linear, QOpenGLTexture::Linear);
    m_hudProg->bind();
    m_hudProg->setUniformValue("uTex", 0);
    tex.bind(0);
    m_hudVao.bind();
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    m_hudVao.release();
    tex.release();
    m_hudProg->release();
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}

void ViewportWidget::drawDynamic(const std::vector<DynVertex>& tris, bool blend) {
    if (tris.empty()) return;
    if (blend) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
    }
    m_dynVao.bind();
    m_dynVbo.bind();
    m_dynVbo.allocate(tris.data(), int(tris.size() * sizeof(DynVertex)));
    glDrawArrays(GL_TRIANGLES, 0, GLsizei(tris.size()));
    m_dynVao.release();
    if (blend) {
        glDisable(GL_BLEND);
        glDepthMask(GL_TRUE);
    }
}

void ViewportWidget::drawLines(const std::vector<DynVertex>& lines) {
    if (lines.empty()) return;
    m_dynVao.bind();
    m_dynVbo.bind();
    m_dynVbo.allocate(lines.data(), int(lines.size() * sizeof(DynVertex)));
    glDrawArrays(GL_LINES, 0, GLsizei(lines.size()));
    m_dynVao.release();
}

// ------------------------------------------------------------------ geometry builders

void ViewportWidget::addLine(std::vector<DynVertex>& out, const Vec3& a, const Vec3& b, const QColor& c) {
    out.push_back({float(a.x), float(a.y), float(a.z), 0, 1, 0, float(c.redF()), float(c.greenF()), float(c.blueF()),
                   float(c.alphaF())});
    out.push_back({float(b.x), float(b.y), float(b.z), 0, 1, 0, float(c.redF()), float(c.greenF()), float(c.blueF()),
                   float(c.alphaF())});
}

void ViewportWidget::addPrism(std::vector<DynVertex>& out, const Vec3& a, const Vec3& b, double r, const QColor& c,
                              int sides) {
    const Vec3 axis = b - a;
    if (length(axis) < 1e-9) return;
    const Vec3 d = normalize(axis);
    const Vec3 helper = std::abs(d.y) < 0.9 ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    const Vec3 u = normalize(cross(d, helper)), v = cross(d, u);
    const float cr = float(c.redF()), cg = float(c.greenF()), cb = float(c.blueF()), ca = float(c.alphaF());
    auto V = [&](const Vec3& p, const Vec3& n) {
        out.push_back({float(p.x), float(p.y), float(p.z), float(n.x), float(n.y), float(n.z), cr, cg, cb, ca});
    };
    for (int i = 0; i < sides; ++i) {
        const double a0 = 2 * std::numbers::pi * i / sides, a1 = 2 * std::numbers::pi * (i + 1) / sides;
        const Vec3 n0 = u * std::cos(a0) + v * std::sin(a0), n1 = u * std::cos(a1) + v * std::sin(a1);
        const Vec3 p0 = a + n0 * r, p1 = a + n1 * r, q0 = b + n0 * r, q1 = b + n1 * r;
        V(p0, n0); V(p1, n1); V(q1, n1);
        V(p0, n0); V(q1, n1); V(q0, n0);
        V(a, -d); V(p1, -d); V(p0, -d);
        V(b, d); V(q0, d); V(q1, d);
    }
}

void ViewportWidget::addSphere(std::vector<DynVertex>& out, const Vec3& c, double r, const QColor& col) {
    const int stacks = 8, slices = 12;
    const float cr = float(col.redF()), cg = float(col.greenF()), cb = float(col.blueF()), ca = float(col.alphaF());
    auto P = [&](int i, int j) {
        const double th = std::numbers::pi * i / stacks, ph = 2 * std::numbers::pi * j / slices;
        return Vec3{std::sin(th) * std::cos(ph), std::cos(th), std::sin(th) * std::sin(ph)};
    };
    auto V = [&](const Vec3& n) {
        const Vec3 p = c + n * r;
        out.push_back({float(p.x), float(p.y), float(p.z), float(n.x), float(n.y), float(n.z), cr, cg, cb, ca});
    };
    for (int i = 0; i < stacks; ++i)
        for (int j = 0; j < slices; ++j) {
            V(P(i, j)); V(P(i + 1, j)); V(P(i + 1, j + 1));
            V(P(i, j)); V(P(i + 1, j + 1)); V(P(i, j + 1));
        }
}

void ViewportWidget::addCone(std::vector<DynVertex>& out, const Vec3& apex, const Vec3& axisIn, double len,
                             double halfDeg, const QColor& c) {
    const auto dirs = TrajectoryTool::coneBoundary(axisIn, halfDeg, 24);
    const float cr = float(c.redF()), cg = float(c.greenF()), cb = float(c.blueF()), ca = float(c.alphaF());
    for (size_t i = 0; i < dirs.size(); ++i) {
        const Vec3 p0 = apex + dirs[i] * len, p1 = apex + dirs[(i + 1) % dirs.size()] * len;
        const Vec3 n = normalize(cross(p1 - apex, p0 - apex));
        for (const Vec3& p : {apex, p0, p1})
            out.push_back({float(p.x), float(p.y), float(p.z), float(n.x), float(n.y), float(n.z), cr, cg,
                           cb, ca});
    }
}

void ViewportWidget::buildOverlayGeometry(std::vector<DynVertex>& opaque, std::vector<DynVertex>& transparent,
                                          std::vector<DynVertex>& lines) {
    // Ground grid when no scene is loaded (1 m spacing).
    if (m_parts.empty()) {
        for (int i = -10; i <= 10; ++i) {
            const QColor c = i == 0 ? QColor(120, 130, 150) : QColor(70, 76, 88);
            addLine(lines, {double(i), 0, -10}, {double(i), 0, 10}, c);
            addLine(lines, {-10, 0, double(i)}, {10, 0, double(i)}, c);
        }
    }
    // Evidence placards: stem + numbered tent marker (label drawn in HUD).
    for (const auto& m : m_markers) {
        const bool sel = m.markerId == m_selectedMarker;
        const Vec3 n = m.normal.value_or(Vec3{0, 1, 0});
        const Vec3 top = m.pos + n * 0.12;
        const QColor c = sel ? QColor(239, 68, 68) : QColor(250, 204, 21);
        addPrism(opaque, m.pos, top, 0.008, QColor(40, 40, 40));
        addSphere(opaque, top, sel ? 0.045 : 0.038, c);
    }
    // Measurements.
    for (const auto& mv : m_measurements) {
        const auto& m = mv.record;
        const QColor c = mv.selected ? QColor(239, 68, 68)
                                     : (m.type == MeasurementType::Ruler ? QColor(34, 211, 238) : QColor(244, 114, 182));
        addSphere(opaque, m.start, 0.015, c);
        addSphere(opaque, m.end, 0.015, c);
        if (m.type == MeasurementType::Ruler) {
            addPrism(opaque, m.start, m.end, 0.009, c);
        } else {
            const Vec3 d = normalize(m.end - m.start);
            double fwd = TrajectoryTool::kInfinite, back = TrajectoryTool::kInfinite;
            if (mv.trajectory) {
                if (mv.trajectory->forwardHit) fwd = mv.trajectory->forwardHit->t;
                if (mv.trajectory->backwardHit) back = mv.trajectory->backwardHit->t;
            }
            addPrism(opaque, m.start, m.end, 0.005, c);
            addPrism(opaque, m.end, m.end + d * fwd, 0.003, c.darker(130));
            addPrism(opaque, m.start, m.start - d * back, 0.003, c);
            if (m.coneAngleDeg > 0) {
                QColor cc = c;
                cc.setAlphaF(0.18);
                addCone(transparent, m.start, -d, back, m.coneAngleDeg, cc);
                if (mv.trajectory)
                    for (size_t i = 0; i < mv.trajectory->originZone.size(); ++i)
                        addLine(lines, mv.trajectory->originZone[i],
                                mv.trajectory->originZone[(i + 1) % mv.trajectory->originZone.size()], QColor(255, 255, 255));
            }
        }
    }
    // Mannequins.
    for (const auto& a : m_actors) {
        if (a.actorId == m_povActor && m_cam.mode() == CameraMode::ActorPOV) continue;
        const auto& j = a.skeleton.joints;
        const double H = length(j[Head] - j[Pelvis]) / 0.40 * 1.0; // approx stature
        const double limbR = std::clamp(H * 0.028, 0.03, 0.06);
        QColor c = a.color;
        if (a.selected) c = c.lighter(135);
        for (const auto& [b0, b1] : Skeleton::bones()) {
            double r = limbR;
            if ((b0 == Pelvis && b1 == Chest) || (b0 == Chest && b1 == Neck)) r = limbR * 2.4;
            addPrism(opaque, j[b0], j[b1], r, c, 10);
            addSphere(opaque, j[b1], r * 1.05, c);
        }
        addSphere(opaque, j[Head], H * 0.06, c.lighter(115));
        // Gaze ray (sightline) for the selected actor.
        if (a.selected) addLine(lines, a.skeleton.eye, a.skeleton.eye + a.skeleton.lookDir * 6.0, QColor(255, 255, 255, 200));
    }
    for (const auto& p : m_pending) addSphere(opaque, p, 0.02, QColor(255, 255, 255));
    for (size_t i = 1; i < m_pathPreview.size(); ++i)
        addLine(lines, m_pathPreview[i - 1] + Vec3{0, 0.02, 0}, m_pathPreview[i] + Vec3{0, 0.02, 0}, QColor(250, 250, 120));
}

// ------------------------------------------------------------------ HUD

void ViewportWidget::paintHud(QPainter& p) {
    QFont f = font();
    f.setPointSizeF(9.5);
    p.setFont(f);
    double sx, sy;
    // Placard labels.
    for (const auto& m : m_markers) {
        const Vec3 top = m.pos + m.normal.value_or(Vec3{0, 1, 0}) * 0.12;
        if (!m_cam.project(top, sx, sy)) continue;
        const bool sel = m.markerId == m_selectedMarker;
        const QString text = m.label;
        const QRectF r(sx - 18, sy - 30, 36, 18);
        p.setPen(QPen(Qt::black, 1));
        p.setBrush(sel ? QColor(239, 68, 68) : QColor(250, 204, 21));
        p.drawRoundedRect(r, 3, 3);
        p.setPen(Qt::black);
        p.drawText(r, Qt::AlignCenter, text);
    }
    // Measurement labels.
    for (const auto& mv : m_measurements) {
        const auto& m = mv.record;
        if (!m_cam.project((m.start + m.end) * 0.5, sx, sy)) continue;
        QString text;
        if (m.type == MeasurementType::Ruler) {
            const auto rd = MeasurementTool::measure(m.start, m.end);
            text = QString("%1 cm / %2 in").arg(rd.distanceCm, 0, 'f', 1).arg(rd.distanceIn, 0, 'f', 1);
        } else {
            text = QString("%1  az %2°  el %3°  ±%4°")
                       .arg(m.label.isEmpty() ? "Trajectory" : m.label)
                       .arg(mv.trajectory ? mv.trajectory->azimuthDeg : 0, 0, 'f', 1)
                       .arg(mv.trajectory ? mv.trajectory->elevationDeg : 0, 0, 'f', 1)
                       .arg(m.coneAngleDeg, 0, 'f', 1);
        }
        const QRectF br = p.fontMetrics().boundingRect(text).adjusted(-5, -3, 5, 3);
        const QRectF r(sx - br.width() / 2, sy - br.height() - 6, br.width(), br.height());
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 170));
        p.drawRoundedRect(r, 3, 3);
        p.setPen(Qt::white);
        p.drawText(r, Qt::AlignCenter, text);
    }
    // Actor name tags.
    for (const auto& a : m_actors) {
        if (a.actorId == m_povActor && m_cam.mode() == CameraMode::ActorPOV) continue;
        const Vec3 above = a.skeleton.joints[Head] + Vec3{0, 0.25, 0};
        if (!m_cam.project(above, sx, sy)) continue;
        const QString text = a.name + "  ·  " + a.action;
        const QRectF br = p.fontMetrics().boundingRect(text).adjusted(-6, -3, 6, 3);
        const QRectF r(sx - br.width() / 2, sy - br.height(), br.width(), br.height());
        p.setPen(Qt::NoPen);
        p.setBrush(a.color);
        p.drawRoundedRect(r, 4, 4);
        p.setPen(Qt::white);
        p.drawText(r, Qt::AlignCenter, text);
    }

    if (m_capturing) return; // report captures: keep scene labels, drop UI panels
    // HUD panels.
    auto panel = [&](const QRectF& r) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(10, 12, 16, 190));
        p.drawRoundedRect(r, 6, 6);
    };
    const QStringList left{m_hudMode, m_hudScale, QString("Camera: %1").arg([&] {
                               switch (m_cam.mode()) {
                               case CameraMode::FreeFly: return QString("Free-Fly (WASD + right-drag)");
                               case CameraMode::Orbit: return QString("Orbit (right-drag, middle-pan, wheel)");
                               case CameraMode::TopDownOrtho: return QString("Top-Down Ortho");
                               default: return QString("Actor Eye-POV");
                               }
                           }()),
                           m_hudTool};
    const int lh = p.fontMetrics().height() + 2;
    const QRectF lr(10, 10, 360, lh * left.size() + 12);
    panel(lr);
    p.setPen(QColor(230, 232, 236));
    for (int i = 0; i < left.size(); ++i) p.drawText(QPointF(lr.left() + 10, lr.top() + 6 + lh * (i + 1) - 4), left[i]);

    QFont big = f;
    big.setPointSizeF(18);
    big.setFamily("monospace");
    p.setFont(big);
    const QRectF cr(width() - 150, 10, 140, 40);
    panel(cr);
    p.setPen(QColor(250, 250, 250));
    p.drawText(cr, Qt::AlignCenter, m_hudClock);
    p.setFont(f);

    if (m_incident) {
        const auto& L = *m_incident;
        const QString s = QString("Sun az %1° el %2°  ·  Moon el %3° (%4% lit)  ·  %5")
                              .arg(L.sun.azimuthDeg, 0, 'f', 1)
                              .arg(L.sun.elevationDeg, 0, 'f', 1)
                              .arg(L.moon.elevationDeg, 0, 'f', 1)
                              .arg(qRound(L.moonIllumination * 100))
                              .arg(L.period);
        const QRectF br = p.fontMetrics().boundingRect(s).adjusted(-8, -4, 8, 4);
        const QRectF r(10, height() - br.height() - 10, br.width(), br.height());
        panel(r);
        p.setPen(QColor(230, 232, 236));
        p.drawText(r, Qt::AlignCenter, s);
    }
    if (m_cam.mode() == CameraMode::ActorPOV) {
        p.setPen(QPen(QColor(255, 255, 255, 160), 1));
        const QPointF c(width() / 2.0, height() / 2.0);
        p.drawLine(c - QPointF(10, 0), c + QPointF(10, 0));
        p.drawLine(c - QPointF(0, 10), c + QPointF(0, 10));
    }
}

// ------------------------------------------------------------------ capture

QImage ViewportWidget::capture(CameraMode mode, const QSize& size) {
    const CameraMode prev = m_cam.mode();
    m_cam.setMode(mode);
    if (mode == CameraMode::TopDownOrtho) {
        Aabb b = m_bounds;
        if (b.valid()) m_cam.frame(b);
    }
    m_capturing = true;
    QImage img = grabFramebuffer();
    m_capturing = false;
    m_cam.setMode(prev);
    update();
    return size.isValid() ? img.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation) : img;
}

// ------------------------------------------------------------------ input

void ViewportWidget::mousePressEvent(QMouseEvent* e) {
    m_lastMouse = e->pos();
    m_pressPos = e->pos();
    m_buttons = e->buttons();
    setFocus();
}

void ViewportWidget::mouseMoveEvent(QMouseEvent* e) {
    const QPoint d = e->pos() - m_lastMouse;
    m_lastMouse = e->pos();
    if (e->buttons() & Qt::RightButton) {
        if (m_cam.mode() == CameraMode::TopDownOrtho) m_cam.pan(d.x(), d.y());
        else if (m_cam.mode() != CameraMode::ActorPOV) m_cam.rotate(d.x(), d.y());
        update();
    } else if (e->buttons() & Qt::MiddleButton) {
        m_cam.pan(d.x(), d.y());
        update();
    } else if (!e->buttons()) {
        emit hoverRay(m_cam.screenRay(e->position().x(), e->position().y()));
    }
}

void ViewportWidget::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton && (e->pos() - m_pressPos).manhattanLength() < 5)
        emit surfaceClicked(m_cam.screenRay(e->position().x(), e->position().y()), e->modifiers());
}

void ViewportWidget::wheelEvent(QWheelEvent* e) {
    m_cam.zoom(e->angleDelta().y() / 120.0);
    update();
}

void ViewportWidget::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_F) {
        frameScene();
        return;
    }
    m_keys.insert(e->key());
    QOpenGLWidget::keyPressEvent(e);
}

void ViewportWidget::keyReleaseEvent(QKeyEvent* e) {
    m_keys.remove(e->key());
    QOpenGLWidget::keyReleaseEvent(e);
}

void ViewportWidget::tickFly() {
    const double dt = std::min(0.1, m_flyClock.restart() / 1000.0);
    if (m_cam.mode() != CameraMode::FreeFly || m_keys.isEmpty()) return;
    const double speed = (m_keys.contains(Qt::Key_Shift) ? 4.0 : 1.5) * dt;
    double f = 0, r = 0, u = 0;
    if (m_keys.contains(Qt::Key_W)) f += speed;
    if (m_keys.contains(Qt::Key_S)) f -= speed;
    if (m_keys.contains(Qt::Key_D)) r += speed;
    if (m_keys.contains(Qt::Key_A)) r -= speed;
    if (m_keys.contains(Qt::Key_E)) u += speed;
    if (m_keys.contains(Qt::Key_Q)) u -= speed;
    if (f || r || u) {
        m_cam.moveLocal(f, r, u);
        update();
    }
}

} // namespace veritas
