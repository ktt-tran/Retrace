#pragma once
// Camera modes from the PRD: Free-Fly, Orbit, Top-Down Orthographic and
// Actor Eye-POV. Conventions: +Y up, yaw 0 looks toward -Z ("north"),
// yaw 90 looks toward +X ("east").
#include "core/Math.h"
#include <QMatrix4x4>

namespace veritas {

enum class CameraMode { FreeFly, Orbit, TopDownOrtho, ActorPOV };

class CameraController {
public:
    void setMode(CameraMode m) { m_mode = m; }
    CameraMode mode() const { return m_mode; }
    void setViewportSize(int w, int h) { m_w = std::max(1, w); m_h = std::max(1, h); }
    void setFovDeg(double f) { m_fov = f; }
    double fovDeg() const { return m_fov; }

    // Free-fly / POV pose
    Vec3 position() const;
    Vec3 forward() const;
    double yawDeg() const { return m_yaw; }
    double pitchDeg() const { return m_pitch; }
    void setPose(const Vec3& pos, double yawDeg, double pitchDeg);

    // Orbit / ortho
    void setTarget(const Vec3& t) { m_target = t; }
    Vec3 target() const { return m_target; }
    void setOrbitDistance(double d) { m_distance = std::max(0.05, d); }
    double orbitDistance() const { return m_distance; }
    double orthoHalfHeight() const { return m_orthoHalf; }

    // Input
    void rotate(double dxPixels, double dyPixels);
    void pan(double dxPixels, double dyPixels);
    void zoom(double wheelSteps);
    void moveLocal(double forwardAmt, double rightAmt, double upAmt);

    void frame(const Aabb& box);

    QMatrix4x4 viewMatrix() const;
    QMatrix4x4 projectionMatrix() const;
    Ray screenRay(double x, double y) const;
    // Project world point to pixel coordinates; returns false if behind camera.
    bool project(const Vec3& p, double& sx, double& sy) const;

private:
    CameraMode m_mode = CameraMode::Orbit;
    int m_w = 800, m_h = 600;
    double m_fov = 60.0;
    Vec3 m_pos{0, 1.6, 5};
    double m_yaw = 0, m_pitch = -10;
    Vec3 m_target{0, 0, 0};
    double m_distance = 8.0;
    double m_orbitYaw = 35, m_orbitPitch = -52;
    double m_orthoHalf = 6.0;
};

} // namespace veritas
