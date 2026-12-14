#include "viewport/CameraController.h"
#include <algorithm>

namespace veritas {

static Vec3 dirFromYawPitch(double yawDeg, double pitchDeg) {
    const double y = degToRad(yawDeg), p = degToRad(pitchDeg);
    return {std::sin(y) * std::cos(p), std::sin(p), -std::cos(y) * std::cos(p)};
}
static QVector3D qv(const Vec3& v) { return {float(v.x), float(v.y), float(v.z)}; }

Vec3 CameraController::position() const {
    switch (m_mode) {
    case CameraMode::Orbit: return m_target - dirFromYawPitch(m_orbitYaw, m_orbitPitch) * m_distance;
    case CameraMode::TopDownOrtho: return m_target + Vec3{0, 100, 0};
    default: return m_pos;
    }
}

Vec3 CameraController::forward() const {
    switch (m_mode) {
    case CameraMode::Orbit: return dirFromYawPitch(m_orbitYaw, m_orbitPitch);
    case CameraMode::TopDownOrtho: return {0, -1, 0};
    default: return dirFromYawPitch(m_yaw, m_pitch);
    }
}

void CameraController::setPose(const Vec3& pos, double yawDeg, double pitchDeg) {
    m_pos = pos;
    m_yaw = yawDeg;
    m_pitch = std::clamp(pitchDeg, -89.0, 89.0);
}

void CameraController::rotate(double dx, double dy) {
    constexpr double s = 0.25;
    switch (m_mode) {
    case CameraMode::Orbit:
        m_orbitYaw += dx * s;
        m_orbitPitch = std::clamp(m_orbitPitch - dy * s, -89.0, 89.0);
        break;
    case CameraMode::TopDownOrtho: break;
    default:
        m_yaw += dx * s;
        m_pitch = std::clamp(m_pitch - dy * s, -89.0, 89.0);
    }
}

void CameraController::pan(double dx, double dy) {
    if (m_mode == CameraMode::TopDownOrtho) {
        const double k = 2.0 * m_orthoHalf / m_h;
        m_target += Vec3{-dx * k, 0, -dy * k};
        return;
    }
    const Vec3 f = forward();
    const Vec3 r = normalize(cross(f, {0, 1, 0}));
    const Vec3 u = cross(r, f);
    const double k = (m_mode == CameraMode::Orbit ? m_distance : 3.0) * 0.0015;
    const Vec3 delta = r * (-dx * k) + u * (dy * k);
    if (m_mode == CameraMode::Orbit) m_target += delta;
    else m_pos += delta;
}

void CameraController::zoom(double steps) {
    const double f = std::pow(0.88, steps);
    switch (m_mode) {
    case CameraMode::Orbit: m_distance = std::clamp(m_distance * f, 0.1, 5000.0); break;
    case CameraMode::TopDownOrtho: m_orthoHalf = std::clamp(m_orthoHalf * f, 0.1, 5000.0); break;
    case CameraMode::FreeFly: m_pos += forward() * (steps * 0.3); break;
    case CameraMode::ActorPOV: m_fov = std::clamp(m_fov / std::pow(1.1, steps), 10.0, 100.0); break;
    }
}

void CameraController::moveLocal(double fw, double rt, double up) {
    if (m_mode != CameraMode::FreeFly) return;
    const Vec3 f = forward();
    const Vec3 r = normalize(cross(f, {0, 1, 0}));
    m_pos += f * fw + r * rt + Vec3{0, up, 0};
}

void CameraController::frame(const Aabb& box) {
    if (!box.valid()) return;
    m_target = box.center();
    const Vec3 s = box.size();
    const double radius = std::max(0.5, length(s) * 0.5);
    m_distance = radius / std::tan(degToRad(m_fov * 0.5)) * 1.1;
    m_orthoHalf = std::max(s.x * double(m_h) / m_w, s.z) * 0.55 + 0.25;
    m_pos = position();
    if (m_mode == CameraMode::FreeFly) m_pos = m_target - dirFromYawPitch(m_yaw, m_pitch) * m_distance;
}

QMatrix4x4 CameraController::viewMatrix() const {
    QMatrix4x4 v;
    const Vec3 eye = position();
    const Vec3 up = m_mode == CameraMode::TopDownOrtho ? Vec3{0, 0, -1} : Vec3{0, 1, 0};
    v.lookAt(qv(eye), qv(eye + forward()), qv(up));
    return v;
}

QMatrix4x4 CameraController::projectionMatrix() const {
    QMatrix4x4 p;
    const float aspect = float(m_w) / float(m_h);
    if (m_mode == CameraMode::TopDownOrtho) {
        const float h = float(m_orthoHalf);
        p.ortho(-h * aspect, h * aspect, -h, h, 0.1f, 1000.f);
    } else {
        p.perspective(float(m_fov), aspect, 0.02f, 2000.f);
    }
    return p;
}

Ray CameraController::screenRay(double x, double y) const {
    const QMatrix4x4 inv = (projectionMatrix() * viewMatrix()).inverted();
    const float nx = float(2.0 * x / m_w - 1.0), ny = float(1.0 - 2.0 * y / m_h);
    const QVector3D a = inv.map(QVector3D(nx, ny, -1.f));
    const QVector3D b = inv.map(QVector3D(nx, ny, 1.f));
    const Vec3 o{a.x(), a.y(), a.z()};
    return {o, normalize(Vec3{b.x(), b.y(), b.z()} - o)};
}

bool CameraController::project(const Vec3& p, double& sx, double& sy) const {
    const QVector4D c = projectionMatrix() * viewMatrix() * QVector4D(qv(p), 1.f);
    if (c.w() <= 1e-6f) return false;
    sx = (c.x() / c.w() * 0.5 + 0.5) * m_w;
    sy = (1.0 - (c.y() / c.w() * 0.5 + 0.5)) * m_h;
    return c.z() / c.w() <= 1.0;
}

} // namespace veritas
