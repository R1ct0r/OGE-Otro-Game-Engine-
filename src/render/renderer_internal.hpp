#pragma once

// Constants and small geometry helpers shared by the renderer_*.cpp files.
// Moved verbatim from src/render/renderer.cpp during the Step 3 reorganisation (no behaviour change).

#include "render/renderer.hpp"

#include <glm/glm.hpp>
#include <vector>

namespace oge::render_detail {

inline constexpr float kPi = 3.14159265359f;
inline constexpr float kTwoPi = 6.28318530718f;
inline constexpr int kMaxLights = 8;

struct VertexPN {
    float x, y, z;
    float nx, ny, nz;
};

struct CursorVertex {
    float ox, oy;
    float r, g, b, a;
};

inline void PushTriangle(
    std::vector<VertexPN>& out,
    const glm::vec3& a, const glm::vec3& na,
    const glm::vec3& b, const glm::vec3& nb,
    const glm::vec3& c, const glm::vec3& nc
) {
    out.push_back({a.x, a.y, a.z, na.x, na.y, na.z});
    out.push_back({b.x, b.y, b.z, nb.x, nb.y, nb.z});
    out.push_back({c.x, c.y, c.z, nc.x, nc.y, nc.z});
}

inline void UploadMeshPN(const std::vector<VertexPN>& verts, GLuint& vao, GLuint& vbo, GLsizei& count) {
    count = static_cast<GLsizei>(verts.size());
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(VertexPN)), verts.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(VertexPN), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(VertexPN), reinterpret_cast<void*>(3 * sizeof(float)));
    glBindVertexArray(0);
}

} // namespace oge::render_detail
