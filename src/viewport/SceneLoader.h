#pragma once
// Loads the reconstructed visual mesh (.glb/.gltf/.obj via Assimp) for
// rendering and a collision mesh (.obj or any Assimp format) into the
// CollisionWorld used for ray casts.
#include "viewport/CollisionWorld.h"
#include "viewport/Mesh.h"
#include <QString>
#include <optional>

namespace veritas {

class SceneLoader {
public:
    static std::optional<SceneMesh> loadVisual(const QString& path, QString* error = nullptr);
    static std::optional<std::vector<Triangle>> loadTriangles(const QString& path, QString* error = nullptr);
    static std::vector<Triangle> trianglesFromMesh(const SceneMesh& m);
    static void scaleMesh(SceneMesh& m, double factor);
};

} // namespace veritas
