#include "viewport/SceneLoader.h"

#include <QFileInfo>
#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

namespace veritas {

namespace {

aiMatrix4x4 accumulate(const aiNode* n) {
    aiMatrix4x4 m = n->mTransformation;
    for (const aiNode* p = n->mParent; p; p = p->mParent) m = p->mTransformation * m;
    return m;
}

QImage loadMaterialTexture(const aiScene* scene, const aiMaterial* mat, const QString& baseDir) {
    for (aiTextureType type : {aiTextureType_BASE_COLOR, aiTextureType_DIFFUSE}) {
        aiString p;
        if (mat->GetTexture(type, 0, &p) != AI_SUCCESS) continue;
        if (const aiTexture* emb = scene->GetEmbeddedTexture(p.C_Str())) {
            if (emb->mHeight == 0) { // compressed (png/jpg) blob
                QImage img;
                img.loadFromData(reinterpret_cast<const uchar*>(emb->pcData), static_cast<int>(emb->mWidth));
                return img;
            }
            QImage img(static_cast<int>(emb->mWidth), static_cast<int>(emb->mHeight), QImage::Format_RGBA8888);
            for (unsigned y = 0; y < emb->mHeight; ++y)
                for (unsigned x = 0; x < emb->mWidth; ++x) {
                    const aiTexel& t = emb->pcData[y * emb->mWidth + x];
                    img.setPixel(x, y, qRgba(t.r, t.g, t.b, t.a));
                }
            return img;
        }
        QImage img(baseDir + "/" + QString::fromUtf8(p.C_Str()));
        if (!img.isNull()) return img;
    }
    return {};
}

const aiScene* import(Assimp::Importer& imp, const QString& path, unsigned extra, QString* error) {
    const aiScene* s = imp.ReadFile(path.toStdString(), aiProcess_Triangulate | aiProcess_JoinIdenticalVertices |
                                                            aiProcess_GenSmoothNormals | extra);
    if (!s || !s->mRootNode) {
        if (error) *error = QString::fromUtf8(imp.GetErrorString());
        return nullptr;
    }
    return s;
}

template <typename Fn> void forEachMeshInstance(const aiScene* s, const aiNode* n, Fn&& fn) {
    const aiMatrix4x4 m = accumulate(n);
    for (unsigned i = 0; i < n->mNumMeshes; ++i) fn(s->mMeshes[n->mMeshes[i]], m);
    for (unsigned c = 0; c < n->mNumChildren; ++c) forEachMeshInstance(s, n->mChildren[c], fn);
}

} // namespace

std::optional<SceneMesh> SceneLoader::loadVisual(const QString& path, QString* error) {
    Assimp::Importer imp;
    const aiScene* s = import(imp, path, aiProcess_FlipUVs, error);
    if (!s) return std::nullopt;
    const QString baseDir = QFileInfo(path).absolutePath();
    SceneMesh out;
    forEachMeshInstance(s, s->mRootNode, [&](const aiMesh* mesh, const aiMatrix4x4& m) {
        SubMesh part;
        aiMatrix3x3 nm(m);
        nm.Inverse().Transpose();
        part.vertices.reserve(mesh->mNumVertices);
        for (unsigned v = 0; v < mesh->mNumVertices; ++v) {
            const aiVector3D p = m * mesh->mVertices[v];
            aiVector3D n = mesh->mNormals ? nm * mesh->mNormals[v] : aiVector3D(0, 1, 0);
            n.Normalize();
            const aiVector3D uv = mesh->mTextureCoords[0] ? mesh->mTextureCoords[0][v] : aiVector3D();
            part.vertices.push_back({p.x, p.y, p.z, n.x, n.y, n.z, uv.x, uv.y});
        }
        for (unsigned f = 0; f < mesh->mNumFaces; ++f) {
            const aiFace& face = mesh->mFaces[f];
            if (face.mNumIndices != 3) continue;
            part.indices.insert(part.indices.end(), {face.mIndices[0], face.mIndices[1], face.mIndices[2]});
        }
        if (mesh->mMaterialIndex < s->mNumMaterials) {
            const aiMaterial* mat = s->mMaterials[mesh->mMaterialIndex];
            aiColor4D c;
            if (mat->Get(AI_MATKEY_BASE_COLOR, c) == AI_SUCCESS || mat->Get(AI_MATKEY_COLOR_DIFFUSE, c) == AI_SUCCESS)
                part.baseColor = {c.r, c.g, c.b};
            if (mesh->mTextureCoords[0]) part.texture = loadMaterialTexture(s, mat, baseDir);
        }
        out.parts.push_back(std::move(part));
    });
    if (out.parts.empty()) {
        if (error) *error = "File contains no triangle meshes";
        return std::nullopt;
    }
    return out;
}

std::optional<std::vector<Triangle>> SceneLoader::loadTriangles(const QString& path, QString* error) {
    Assimp::Importer imp;
    const aiScene* s = import(imp, path, 0, error);
    if (!s) return std::nullopt;
    std::vector<Triangle> tris;
    forEachMeshInstance(s, s->mRootNode, [&](const aiMesh* mesh, const aiMatrix4x4& m) {
        for (unsigned f = 0; f < mesh->mNumFaces; ++f) {
            const aiFace& face = mesh->mFaces[f];
            if (face.mNumIndices != 3) continue;
            auto P = [&](unsigned i) {
                const aiVector3D p = m * mesh->mVertices[face.mIndices[i]];
                return Vec3{p.x, p.y, p.z};
            };
            tris.push_back({P(0), P(1), P(2)});
        }
    });
    return tris;
}

std::vector<Triangle> SceneLoader::trianglesFromMesh(const SceneMesh& m) {
    std::vector<Triangle> tris;
    for (const auto& part : m.parts)
        for (size_t i = 0; i + 2 < part.indices.size(); i += 3) {
            auto P = [&](uint32_t k) {
                const Vertex& v = part.vertices[k];
                return Vec3{v.px, v.py, v.pz};
            };
            tris.push_back({P(part.indices[i]), P(part.indices[i + 1]), P(part.indices[i + 2])});
        }
    return tris;
}

void SceneLoader::scaleMesh(SceneMesh& m, double factor) {
    const float f = static_cast<float>(factor);
    for (auto& part : m.parts)
        for (auto& v : part.vertices) {
            v.px *= f;
            v.py *= f;
            v.pz *= f;
        }
}

} // namespace veritas
