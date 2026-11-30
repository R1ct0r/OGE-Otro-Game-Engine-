#pragma once

#include "core/gl_loader.hpp"
#include <glm/glm.hpp>
#include <string_view>

namespace oge {

/// Lightweight RAII wrapper around an OpenGL shader program.
class Shader {
public:
    Shader() = default;
    ~Shader();

    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;
    Shader(Shader&& other) noexcept;
    Shader& operator=(Shader&& other) noexcept;

    bool CompileFromSource(std::string_view vertexSource, std::string_view fragmentSource);
    void Bind() const;

    void SetInt(const char* name, int value) const;
    void SetFloat(const char* name, float value) const;
    void SetVec2(const char* name, const glm::vec2& value) const;
    void SetVec3(const char* name, const glm::vec3& value) const;
    void SetVec4(const char* name, const glm::vec4& value) const;
    void SetMat4(const char* name, const glm::mat4& value) const;

    GLuint Id() const { return programId_; }

private:
    static GLuint CompileStage(GLenum type, std::string_view source);
    GLuint programId_ = 0;
};

} // namespace oge
