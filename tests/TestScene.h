#pragma once
#include "viewport/CollisionWorld.h"
#include <vector>

namespace veritas::test {

// 12 triangles of an axis-aligned box.
inline void addBox(std::vector<Triangle>& t, const Vec3& a, const Vec3& b, bool skipBottom = false) {
    const Vec3 p[8] = {{a.x, a.y, a.z}, {b.x, a.y, a.z}, {b.x, b.y, a.z}, {a.x, b.y, a.z},
                       {a.x, a.y, b.z}, {b.x, a.y, b.z}, {b.x, b.y, b.z}, {a.x, b.y, b.z}};
    auto quad = [&](int i, int j, int k, int l) {
        t.push_back({p[i], p[j], p[k]});
        t.push_back({p[i], p[k], p[l]});
    };
    if (!skipBottom) quad(0, 1, 5, 4);
    quad(3, 7, 6, 2); // top
    quad(0, 3, 2, 1); // -z
    quad(4, 5, 6, 7); // +z
    quad(0, 4, 7, 3); // -x
    quad(1, 2, 6, 5); // +x
}

// 6 m x 2.6 m x 8 m room (x: -3..3, z: -4..4), optional table in the middle.
inline std::vector<Triangle> makeRoom(bool withTable) {
    std::vector<Triangle> t;
    addBox(t, {-3, 0, -4}, {3, 2.6, 4});
    if (withTable) addBox(t, {-1.5, 0, -0.5}, {3.0, 0.75, 0.5}, true);
    return t;
}

} // namespace veritas::test
