#pragma once
#include <QImage>
#include <QString>
#include <QVector3D>
#include <cstdint>
#include <vector>

namespace veritas {

struct Vertex {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
};

struct SubMesh {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    QVector3D baseColor{0.75f, 0.75f, 0.75f};
    QImage texture; // null if untextured
};

struct SceneMesh {
    std::vector<SubMesh> parts;
    size_t triangleCount() const {
        size_t n = 0;
        for (const auto& p : parts) n += p.indices.size() / 3;
        return n;
    }
};

} // namespace veritas
