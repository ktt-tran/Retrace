#include "simulation/NavMeshRouter.h"
#include <algorithm>
#include <cstdint>
#include <queue>

namespace veritas {

void NavMeshRouter::clear() {
    m_walkable.clear();
    m_floorY.clear();
    m_w = m_h = 0;
}

void NavMeshRouter::build(const CollisionWorld& world, const NavParams& p) {
    clear();
    m_p = p;
    if (world.empty()) return;
    const Aabb b = world.bounds();
    m_minX = b.min.x;
    m_minZ = b.min.z;
    m_w = std::max(1, static_cast<int>(std::ceil((b.max.x - b.min.x) / p.cellSize)));
    m_h = std::max(1, static_cast<int>(std::ceil((b.max.z - b.min.z) / p.cellSize)));
    if (static_cast<long long>(m_w) * m_h > 4'000'000) { // keep memory bounded on huge scenes
        const double scale = std::sqrt(static_cast<double>(m_w) * m_h / 4'000'000.0);
        m_p.cellSize *= scale;
        m_w = std::max(1, static_cast<int>(std::ceil((b.max.x - b.min.x) / m_p.cellSize)));
        m_h = std::max(1, static_cast<int>(std::ceil((b.max.z - b.min.z) / m_p.cellSize)));
    }
    std::vector<uint8_t> raw(static_cast<size_t>(m_w) * m_h, 0);
    m_floorY.assign(raw.size(), static_cast<float>(b.min.y));
    for (int z = 0; z < m_h; ++z)
        for (int x = 0; x < m_w; ++x) {
            const Vec3 c = cellCenter(x, z);
            // Lowest surface: cast upward from below the scene.
            auto floor = world.castRay({{c.x, b.min.y - 1.0, c.z}, {0, 1, 0}});
            if (!floor || std::abs(floor->normal.y) < 0.7) continue;
            // Climb through thin layers (slab underside -> top, rugs, thresholds) to the walking surface.
            for (int guard = 0; guard < 8; ++guard) {
                auto next = world.castRay({floor->point + Vec3{0, 1e-4, 0}, {0, 1, 0}}, m_p.stepHeight);
                if (!next || std::abs(next->normal.y) < 0.7) break;
                floor = next;
            }
            m_floorY[z * m_w + x] = static_cast<float>(floor->point.y);
            const double startY = floor->point.y + m_p.stepHeight;
            auto ceiling = world.castRay({{c.x, startY, c.z}, {0, 1, 0}}, m_p.agentHeight - m_p.stepHeight);
            raw[z * m_w + x] = ceiling ? 0 : 1;
        }
    // Erode walkable area by agent radius.
    const int r = static_cast<int>(std::ceil(m_p.agentRadius / m_p.cellSize));
    m_walkable.assign(raw.size(), 0);
    for (int z = 0; z < m_h; ++z)
        for (int x = 0; x < m_w; ++x) {
            if (!raw[z * m_w + x]) continue;
            bool ok = true;
            for (int dz = -r; dz <= r && ok; ++dz)
                for (int dx = -r; dx <= r && ok; ++dx) {
                    if (dx * dx + dz * dz > r * r) continue;
                    const int nx = x + dx, nz = z + dz;
                    if (nx < 0 || nz < 0 || nx >= m_w || nz >= m_h || !raw[nz * m_w + nx]) ok = false;
                }
            m_walkable[z * m_w + x] = ok ? 1 : 0;
        }
}

bool NavMeshRouter::cellOf(const Vec3& p, int& cx, int& cz) const {
    cx = static_cast<int>(std::floor((p.x - m_minX) / m_p.cellSize));
    cz = static_cast<int>(std::floor((p.z - m_minZ) / m_p.cellSize));
    return cx >= 0 && cz >= 0 && cx < m_w && cz < m_h;
}

Vec3 NavMeshRouter::cellCenter(int cx, int cz) const {
    const double y = m_floorY.empty() ? 0.0 : m_floorY[cz * m_w + cx];
    return {m_minX + (cx + 0.5) * m_p.cellSize, y, m_minZ + (cz + 0.5) * m_p.cellSize};
}

bool NavMeshRouter::walkableAt(const Vec3& p) const {
    int x, z;
    return cellOf(p, x, z) && walkable(x, z);
}

double NavMeshRouter::floorHeightAt(const Vec3& p) const {
    int x, z;
    return cellOf(p, x, z) ? m_floorY[z * m_w + x] : p.y;
}

bool NavMeshRouter::lineOfSight(int x0, int z0, int x1, int z1) const {
    const int steps = std::max(std::abs(x1 - x0), std::abs(z1 - z0)) * 2 + 1;
    for (int i = 0; i <= steps; ++i) {
        const double t = static_cast<double>(i) / steps;
        const int x = static_cast<int>(std::lround(x0 + (x1 - x0) * t));
        const int z = static_cast<int>(std::lround(z0 + (z1 - z0) * t));
        if (!walkable(x, z)) return false;
    }
    return true;
}

bool NavMeshRouter::nearestWalkable(int& cx, int& cz) const {
    if (walkable(cx, cz)) return true;
    for (int r = 1; r < std::max(m_w, m_h); ++r)
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                if (walkable(cx + dx, cz + dz)) {
                    cx += dx;
                    cz += dz;
                    return true;
                }
            }
    return false;
}

std::vector<Vec3> NavMeshRouter::findPath(const Vec3& a, const Vec3& b) const {
    const std::vector<Vec3> straight{a, b};
    if (!ready()) return straight;
    int sx, sz, gx, gz;
    if (!cellOf(a, sx, sz) || !cellOf(b, gx, gz)) return straight;
    if (!nearestWalkable(sx, sz) || !nearestWalkable(gx, gz)) return straight;
    if (lineOfSight(sx, sz, gx, gz)) return straight;

    const size_t N = static_cast<size_t>(m_w) * m_h;
    std::vector<float> g(N, 1e30f);
    std::vector<int> parent(N, -1);
    std::vector<uint8_t> closed(N, 0);
    using QItem = std::pair<float, int>;
    std::priority_queue<QItem, std::vector<QItem>, std::greater<>> open;
    auto h = [&](int x, int z) {
        const int dx = std::abs(x - gx), dz = std::abs(z - gz);
        return static_cast<float>(std::max(dx, dz) + (std::sqrt(2.0) - 1.0) * std::min(dx, dz));
    };
    const int start = sz * m_w + sx, goal = gz * m_w + gx;
    g[start] = 0;
    open.push({h(sx, sz), start});
    static const int DX[8] = {1, -1, 0, 0, 1, 1, -1, -1};
    static const int DZ[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    while (!open.empty()) {
        const int cur = open.top().second;
        open.pop();
        if (closed[cur]) continue;
        closed[cur] = 1;
        if (cur == goal) break;
        const int cx = cur % m_w, cz = cur / m_w;
        for (int k = 0; k < 8; ++k) {
            const int nx = cx + DX[k], nz = cz + DZ[k];
            if (!walkable(nx, nz)) continue;
            if (k >= 4 && (!walkable(cx + DX[k], cz) || !walkable(cx, cz + DZ[k]))) continue; // no corner cutting
            const int ni = nz * m_w + nx;
            const float ng = g[cur] + (k < 4 ? 1.f : 1.41421356f);
            if (ng < g[ni]) {
                g[ni] = ng;
                parent[ni] = cur;
                open.push({ng + h(nx, nz), ni});
            }
        }
    }
    if (parent[goal] < 0) return straight;

    std::vector<int> cells;
    for (int c = goal; c != -1; c = parent[c]) cells.push_back(c);
    std::reverse(cells.begin(), cells.end());
    // String pulling.
    std::vector<int> pulled{cells.front()};
    size_t anchor = 0;
    for (size_t i = 2; i < cells.size(); ++i) {
        const int ax = cells[anchor] % m_w, az = cells[anchor] / m_w;
        const int bx = cells[i] % m_w, bz = cells[i] / m_w;
        if (!lineOfSight(ax, az, bx, bz)) {
            pulled.push_back(cells[i - 1]);
            anchor = i - 1;
        }
    }
    std::vector<Vec3> out{a};
    for (size_t i = 1; i < pulled.size(); ++i) {
        Vec3 c = cellCenter(pulled[i] % m_w, pulled[i] / m_w);
        c.y = a.y + (b.y - a.y) * (static_cast<double>(i) / pulled.size());
        out.push_back(c);
    }
    out.push_back(b);
    return out;
}

Vec3 NavMeshRouter::nearestWalkablePoint(const Vec3& p) const {
    if (!ready()) return p;
    int x, z;
    cellOf(p, x, z);
    x = std::clamp(x, 0, m_w - 1);
    z = std::clamp(z, 0, m_h - 1);
    if (walkable(x, z)) return {p.x, m_floorY[z * m_w + x], p.z};
    if (!nearestWalkable(x, z)) return p;
    return cellCenter(x, z);
}

double NavMeshRouter::pathLength(const std::vector<Vec3>& path) {
    double L = 0;
    for (size_t i = 1; i < path.size(); ++i) L += length(path[i] - path[i - 1]);
    return L;
}

Vec3 NavMeshRouter::samplePath(const std::vector<Vec3>& path, double s, Vec3* tangent) {
    if (path.empty()) return {};
    if (path.size() == 1) return path[0];
    for (size_t i = 1; i < path.size(); ++i) {
        const Vec3 seg = path[i] - path[i - 1];
        const double L = length(seg);
        if (s <= L || i + 1 == path.size()) {
            if (tangent && L > 1e-9) *tangent = seg / L;
            const double t = L > 1e-9 ? std::clamp(s / L, 0.0, 1.0) : 1.0;
            return lerp(path[i - 1], path[i], t);
        }
        s -= L;
    }
    return path.back();
}

} // namespace veritas
