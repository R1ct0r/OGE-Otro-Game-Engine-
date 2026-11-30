#include "render/shader.hpp"

#include <glm/gtc/type_ptr.hpp>
#include <iostream>
#include <vector>

namespace oge {

Shader::~Shader() {
    if (programId_ != 0) {
        glDeleteProgram(programId_);
    }
}

Shader::Shader(Shader&& other) noexcept : programId_(other.programId_) {
    other.programId_ = 0;
}

Shader& Shader::operator=(Shader&& other) noexcept {
    if (this != &other) {
        if (programId_ != 0) {
            glDeleteProgram(programId_);
        }
        programId_ = other.programId_;
        other.programId_ = 0;
    }
    return *this;
}

GLuint Shader::CompileStage(GLenum type, std::string_view source) {
    const GLuint shader = glCreateShader(type);
    const GLchar* srcPtr = source.data();
    const GLint length = static_cast<GLint>(source.size());
    glShaderSource(shader, 1, &srcPtr, &length);
    glCompileShader(shader);

    GLint compiled = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        GLint logLen = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLen);
        std::vector<char> log(static_cast<size_t>(logLen > 0 ? logLen : 1));
        glGetShaderInfoLog(shader, logLen, nullptr, log.data());
        std::cerr << "[OGE] Shader compile error:\n" << log.data() << '\n';
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

bool Shader::CompileFromSource(std::string_view vertexSource, std::string_view fragmentSource) {
    const GLuint vs = CompileStage(GL_VERTEX_SHADER, vertexSource);
    const GLuint fs = CompileStage(GL_FRAGMENT_SHADER, fragmentSource);
    if (vs == 0 || fs == 0) {
        if (vs != 0) glDeleteShader(vs);
        if (fs != 0) glDeleteShader(fs);
        return false;
    }

    const GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);

    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        GLint logLen = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &logLen);
        std::vector<char> log(static_cast<size_t>(logLen > 0 ? logLen : 1));
        glGetProgramInfoLog(program, logLen, nullptr, log.data());
        std::cerr << "[OGE] Shader link error:\n" << log.data() << '\n';
        glDeleteProgram(program);
        return false;
    }

    if (programId_ != 0) {
        glDeleteProgram(programId_);
    }
    programId_ = program;
    return true;
}

void Shader::Bind() const {
    glUseProgram(programId_);
}

void Shader::SetInt(const char* name, int value) const {
    glUniform1i(glGetUniformLocation(programId_, name), value);
}

void Shader::SetFloat(const char* name, float value) const {
    glUniform1f(glGetUniformLocation(programId_, name), value);
}

void Shader::SetVec2(const char* name, const glm::vec2& value) const {
    glUniform2f(glGetUniformLocation(programId_, name), value.x, value.y);
}

void Shader::SetVec3(const char* name, const glm::vec3& value) const {
    glUniform3f(glGetUniformLocation(programId_, name), value.x, value.y, value.z);
}

void Shader::SetVec4(const char* name, const glm::vec4& value) const {
    glUniform4f(glGetUniformLocation(programId_, name), value.x, value.y, value.z, value.w);
}

void Shader::SetMat4(const char* name, const glm::mat4& value) const {
    glUniformMatrix4fv(glGetUniformLocation(programId_, name), 1, GL_FALSE, glm::value_ptr(value));
}

} // namespace oge
