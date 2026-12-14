#include "forensics/TrajectoryTool.h"
#include "forensics/MeasurementTool.h"
#include <algorithm>

namespace veritas {

double TrajectoryTool::coneRadiusAt(double distance, double deg) { return distance * std::tan(degToRad(deg)); }

std::vector<Vec3> TrajectoryTool::coneBoundary(const Vec3& axisIn, double deg, int samples) {
    const Vec3 axis = normalize(axisIn);
    const Vec3 helper = std::abs(axis.y) < 0.9 ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    const Vec3 u = normalize(cross(axis, helper));
    const Vec3 v = cross(axis, u);
    const double c = std::cos(degToRad(deg)), s = std::sin(degToRad(deg));
    std::vector<Vec3> out;
    out.reserve(samples);
    for (int i = 0; i < samples; ++i) {
        const double a = 2.0 * std::numbers::pi * i / samples;
        out.push_back(normalize(axis * c + (u * std::cos(a) + v * std::sin(a)) * s));
    }
    return out;
}

TrajectoryAnalysis TrajectoryTool::analyze(const Vec3& entry, const Vec3& exit, double cone,
                                           const CollisionWorld* world, int samples) {
    TrajectoryAnalysis r;
    r.direction = normalize(exit - entry);
    const Vec3& d = r.direction;
    r.azimuthDeg = radToDeg(std::atan2(d.x, -d.z));
    if (r.azimuthDeg < 0) r.azimuthDeg += 360.0;
    r.elevationDeg = radToDeg(std::asin(std::clamp(d.y, -1.0, 1.0)));
    if (!world || world->empty()) return r;

    constexpr double nudge = 0.01; // step off the pierced surface
    r.forwardHit = world->castRay({exit + d * nudge, d}, kInfinite);
    if (r.forwardHit) r.forwardHit->t += nudge;
    r.backwardHit = world->castRay({entry - d * nudge, -d}, kInfinite);
    if (r.backwardHit) {
        r.backwardHit->t += nudge;
        r.coneRadiusAtBackwardHitM = coneRadiusAt(r.backwardHit->t, cone);
    }
    if (cone > 0) {
        for (const Vec3& dir : coneBoundary(-d, cone, samples))
            if (auto h = world->castRay({entry - d * nudge, dir}, kInfinite)) r.originZone.push_back(h->point);
        r.originZoneAreaM2 = MeasurementTool::polygonAreaM2(r.originZone);
    }
    return r;
}

} // namespace veritas
