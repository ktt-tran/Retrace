#pragma once
// Triangle-mesh collision world with a BVH for exact ray casts.
// Plays the role of the Jolt MeshShape + CastRay in the PRD; the interface
// (build from triangles, castRay -> point + normal) is what tools depend on.
#include "core/Math.h"
#include <optional>
#include <vector>

namespace veritas {

struct Triangle {
    Vec3 a, b, c;
};

struct RayHit {
    double t = 0;
    Vec3 point;
    Vec3 normal; // faces the ray origin
    int triangle = -1;
};

class CollisionWorld {
public:
    void build(std::vector<Triangle> tris);
    void clear();
    bool empty() const { return m_tris.empty(); }
    size_t triangleCount() const { return m_tris.size(); }
    const std::vector<Triangle>& triangles() const { return m_tris; }
    Aabb bounds() const { return m_bounds; }

    std::optional<RayHit> castRay(const Ray& ray, double maxDist = 1e9) const;

    // Uniformly scales all triangles about the origin and rebuilds the BVH.
    void rescale(double factor);

    static std::optional<double> intersectTriangle(const Ray& r, const Triangle& t);

private:
    struct Node {
        Aabb box;
        int left = -1, right = -1; // child nodes, -1 for leaf
        int first = 0, count = 0;  // leaf triangle range in m_order
    };
    int buildNode(int first, int count, int depth);
    static bool rayBox(const Ray& r, const Vec3& invDir, const Aabb& b, double tMax);

    std::vector<Triangle> m_tris;
    std::vector<int> m_order;
    std::vector<Node> m_nodes;
    Aabb m_bounds;
};

} // namespace veritas
