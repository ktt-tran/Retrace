#include "viewport/CollisionWorld.h"
#include <algorithm>
#include <limits>

namespace veritas {

void CollisionWorld::clear() {
    m_tris.clear();
    m_order.clear();
    m_nodes.clear();
    m_bounds = {};
}

void CollisionWorld::build(std::vector<Triangle> tris) {
    m_tris = std::move(tris);
    m_order.resize(m_tris.size());
    for (size_t i = 0; i < m_order.size(); ++i) m_order[i] = static_cast<int>(i);
    m_nodes.clear();
    m_bounds = {};
    for (const auto& t : m_tris) {
        m_bounds.expand(t.a);
        m_bounds.expand(t.b);
        m_bounds.expand(t.c);
    }
    if (!m_tris.empty()) {
        m_nodes.reserve(2 * m_tris.size() / 4 + 1);
        buildNode(0, static_cast<int>(m_tris.size()), 0);
    }
}

void CollisionWorld::rescale(double factor) {
    for (auto& t : m_tris) {
        t.a = t.a * factor;
        t.b = t.b * factor;
        t.c = t.c * factor;
    }
    build(std::move(m_tris));
}

int CollisionWorld::buildNode(int first, int count, int depth) {
    Node node;
    Aabb centroids;
    for (int i = first; i < first + count; ++i) {
        const auto& t = m_tris[m_order[i]];
        node.box.expand(t.a);
        node.box.expand(t.b);
        node.box.expand(t.c);
        centroids.expand((t.a + t.b + t.c) / 3.0);
    }
    const int idx = static_cast<int>(m_nodes.size());
    m_nodes.push_back(node);
    if (count <= 4 || depth > 40) {
        m_nodes[idx].first = first;
        m_nodes[idx].count = count;
        return idx;
    }
    const Vec3 ext = centroids.size();
    const int axis = (ext.x >= ext.y && ext.x >= ext.z) ? 0 : (ext.y >= ext.z ? 1 : 2);
    auto key = [&](int ti) {
        const auto& t = m_tris[ti];
        const Vec3 c = t.a + t.b + t.c;
        return axis == 0 ? c.x : (axis == 1 ? c.y : c.z);
    };
    const int mid = first + count / 2;
    std::nth_element(m_order.begin() + first, m_order.begin() + mid, m_order.begin() + first + count,
                     [&](int a, int b) { return key(a) < key(b); });
    const int l = buildNode(first, mid - first, depth + 1);
    const int r = buildNode(mid, first + count - mid, depth + 1);
    m_nodes[idx].left = l;
    m_nodes[idx].right = r;
    return idx;
}

bool CollisionWorld::rayBox(const Ray& r, const Vec3& inv, const Aabb& b, double tMax) {
    double t0 = 0, t1 = tMax;
    const double o[3] = {r.origin.x, r.origin.y, r.origin.z};
    const double id[3] = {inv.x, inv.y, inv.z};
    const double mn[3] = {b.min.x, b.min.y, b.min.z};
    const double mx[3] = {b.max.x, b.max.y, b.max.z};
    for (int a = 0; a < 3; ++a) {
        double tn = (mn[a] - o[a]) * id[a];
        double tf = (mx[a] - o[a]) * id[a];
        if (tn > tf) std::swap(tn, tf);
        t0 = std::max(t0, tn);
        t1 = std::min(t1, tf);
        if (t0 > t1) return false;
    }
    return true;
}

std::optional<double> CollisionWorld::intersectTriangle(const Ray& r, const Triangle& t) {
    // Möller–Trumbore, double-sided.
    constexpr double eps = 1e-12;
    const Vec3 e1 = t.b - t.a, e2 = t.c - t.a;
    const Vec3 p = cross(r.dir, e2);
    const double det = dot(e1, p);
    if (std::abs(det) < eps) return std::nullopt;
    const double inv = 1.0 / det;
    const Vec3 s = r.origin - t.a;
    const double u = dot(s, p) * inv;
    if (u < 0 || u > 1) return std::nullopt;
    const Vec3 q = cross(s, e1);
    const double v = dot(r.dir, q) * inv;
    if (v < 0 || u + v > 1) return std::nullopt;
    const double tt = dot(e2, q) * inv;
    if (tt <= 1e-9) return std::nullopt;
    return tt;
}

std::optional<RayHit> CollisionWorld::castRay(const Ray& ray, double maxDist) const {
    if (m_nodes.empty()) return std::nullopt;
    const auto inv = [](double d) { return d != 0 ? 1.0 / d : std::numeric_limits<double>::infinity(); };
    const Vec3 invDir{inv(ray.dir.x), inv(ray.dir.y), inv(ray.dir.z)};
    double best = maxDist;
    int bestTri = -1;
    int stack[128];
    int sp = 0;
    stack[sp++] = 0;
    while (sp) {
        const Node& n = m_nodes[stack[--sp]];
        if (!rayBox(ray, invDir, n.box, best)) continue;
        if (n.left < 0) {
            for (int i = n.first; i < n.first + n.count; ++i) {
                if (auto t = intersectTriangle(ray, m_tris[m_order[i]]); t && *t < best) {
                    best = *t;
                    bestTri = m_order[i];
                }
            }
        } else if (sp < 126) {
            stack[sp++] = n.left;
            stack[sp++] = n.right;
        }
    }
    if (bestTri < 0) return std::nullopt;
    const auto& t = m_tris[bestTri];
    Vec3 nrm = normalize(cross(t.b - t.a, t.c - t.a));
    if (dot(nrm, ray.dir) > 0) nrm = -nrm;
    return RayHit{best, ray.origin + ray.dir * best, nrm, bestTri};
}

} // namespace veritas
