#include "scene/uv_projection.hpp"

#include <cmath>

namespace oge {

void CubeProjectMeshUvs(MeshAsset& mesh, float cubeSize) {
    const size_t n = mesh.vertices.size();
    mesh.cubeProjectedUvs = true;
    mesh.uvs.assign(n, glm::vec2(0.0f));
    if (n < 3) return;
    const float inv = 1.0f / (std::abs(cubeSize) > 1e-6f ? cubeSize : 2.0f);
    for (size_t i = 0; i + 2 < n; i += 3) {
        const glm::vec3& p0 = mesh.vertices[i].position;
        const glm::vec3& p1 = mesh.vertices[i + 1].position;
        const glm::vec3& p2 = mesh.vertices[i + 2].position;
        glm::vec3 fn = glm::cross(p1 - p0, p2 - p0);
        if (glm::dot(fn, fn) < 1e-20f) {
            // Degenerate face: fall back to the averaged vertex normals
            fn = mesh.vertices[i].normal + mesh.vertices[i + 1].normal + mesh.vertices[i + 2].normal;
        }
        const glm::vec3 a = glm::abs(fn);
        // Dominant axis (same rule as Blender's axis_dominant_v3 and OGE's triplanar fallback)
        int cx = 0, cy = 1;           // Z dominant -> XY
        if (a.z >= a.x && a.z >= a.y) {
            cx = 0;
            cy = 1;
        } else if (a.x >= a.y) {      // X dominant -> YZ
            cx = 1;
            cy = 2;
        } else {                      // Y dominant -> XZ
            cx = 0;
            cy = 2;
        }
        for (size_t k = 0; k < 3; ++k) {
            const glm::vec3& p = mesh.vertices[i + k].position;
            mesh.uvs[i + k] = glm::vec2(0.5f + p[cx] * inv, 0.5f + p[cy] * inv);
        }
    }
    // A trailing partial triangle (malformed data) keeps (0,0) so the counts still match
}

bool MeshUvsAreCubeProjected(const MeshAsset& mesh) {
    if (mesh.vertices.size() < 3 || mesh.uvs.size() != mesh.vertices.size()) return false;
    MeshAsset probe;
    probe.vertices = mesh.vertices;
    CubeProjectMeshUvs(probe);
    for (size_t i = 0; i < mesh.uvs.size(); ++i) {
        if (glm::length(mesh.uvs[i] - probe.uvs[i]) > 1e-4f) return false;
    }
    return true;
}

} // namespace oge
