#pragma once
// Walkable-floor grid + A* with line-of-sight smoothing. Fills the
// Recast/Detour role from the PRD for single-storey scenes: a cell is
// walkable if the lowest surface under it faces up and there is at least
// agentHeight of clearance above it (so furniture blocks paths), then the
// blocked area is grown by the agent radius.
#include "viewport/CollisionWorld.h"
#include <cstdint>
#include <vector>

namespace veritas {

struct NavParams {
    double cellSize = 0.1;     // m
    double agentRadius = 0.25; // m
    double agentHeight = 1.7;  // m
    double stepHeight = 0.3;   // m, ignored small obstacles (rugs, thresholds)
};

class NavMeshRouter {
public:
    void build(const CollisionWorld& world, const NavParams& p = {});
    void clear();
    bool ready() const { return !m_walkable.empty(); }
    int width() const { return m_w; }
    int height() const { return m_h; }
    bool walkableAt(const Vec3& p) const;
    double floorHeightAt(const Vec3& p) const;
    // Closest walkable cell centre (floor height) to p; p itself if no grid.
    Vec3 nearestWalkablePoint(const Vec3& p) const;

    // Collision-free path from a to b (XZ plane). Falls back to the straight
    // segment when no grid exists or no path is found.
    std::vector<Vec3> findPath(const Vec3& a, const Vec3& b) const;
    static double pathLength(const std::vector<Vec3>& path);
    static Vec3 samplePath(const std::vector<Vec3>& path, double distance, Vec3* tangent = nullptr);

private:
    bool cellOf(const Vec3& p, int& cx, int& cz) const;
    Vec3 cellCenter(int cx, int cz) const;
    bool walkable(int cx, int cz) const { return cx >= 0 && cz >= 0 && cx < m_w && cz < m_h && m_walkable[cz * m_w + cx]; }
    bool lineOfSight(int x0, int z0, int x1, int z1) const;
    bool nearestWalkable(int& cx, int& cz) const;

    NavParams m_p;
    double m_minX = 0, m_minZ = 0;
    int m_w = 0, m_h = 0;
    std::vector<uint8_t> m_walkable;
    std::vector<float> m_floorY;
};

} // namespace veritas
