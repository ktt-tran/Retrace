#pragma once
// FR-08 trajectory vector + angular error cone. Given an entry and exit point
// (direction of travel entry -> exit), projects the line both ways, finds where
// it meets scene geometry, and traces the boundary of the backward cone to
// outline the zone the projectile could have originated from.
#include "viewport/CollisionWorld.h"
#include <optional>
#include <vector>

namespace veritas {

struct TrajectoryAnalysis {
    Vec3 direction;            // unit, entry -> exit
    double azimuthDeg = 0;     // yaw convention (0 = -Z / north)
    double elevationDeg = 0;   // + upward travel
    std::optional<RayHit> forwardHit;   // beyond the exit point
    std::optional<RayHit> backwardHit;  // behind the entry point (toward origin)
    double coneRadiusAtBackwardHitM = 0;
    std::vector<Vec3> originZone;       // backward cone boundary hits (polygon)
    double originZoneAreaM2 = 0;
};

class TrajectoryTool {
public:
    static constexpr double kInfinite = 1000.0; // metres used to draw "infinite" ray when nothing is hit

    static TrajectoryAnalysis analyze(const Vec3& entry, const Vec3& exit, double coneHalfAngleDeg,
                                      const CollisionWorld* world, int boundarySamples = 32);
    static double coneRadiusAt(double distance, double coneHalfAngleDeg);
    // Unit vectors on the cone of half-angle `deg` around `axis`.
    static std::vector<Vec3> coneBoundary(const Vec3& axis, double deg, int samples);
};

} // namespace veritas
