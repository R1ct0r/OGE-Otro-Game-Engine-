#include "core/gl_loader.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <iostream>

PFNGLGENBUFFERSPROC glGenBuffers = nullptr;
PFNGLDELETEBUFFERSPROC glDeleteBuffers = nullptr;
PFNGLBINDBUFFERPROC glBindBuffer = nullptr;
PFNGLBUFFERDATAPROC glBufferData = nullptr;
PFNGLBUFFERSUBDATAPROC glBufferSubData = nullptr;

PFNGLGENVERTEXARRAYSPROC glGenVertexArrays = nullptr;
PFNGLDELETEVERTEXARRAYSPROC glDeleteVertexArrays = nullptr;
PFNGLBINDVERTEXARRAYPROC glBindVertexArray = nullptr;
PFNGLENABLEVERTEXATTRIBARRAYPROC glEnableVertexAttribArray = nullptr;
PFNGLDISABLEVERTEXATTRIBARRAYPROC glDisableVertexAttribArray = nullptr;
PFNGLVERTEXATTRIBPOINTERPROC glVertexAttribPointer = nullptr;
PFNGLVERTEXATTRIBDIVISORPROC glVertexAttribDivisor = nullptr;
PFNGLDRAWARRAYSINSTANCEDPROC glDrawArraysInstanced = nullptr;

PFNGLCREATESHADERPROC glCreateShader = nullptr;
PFNGLDELETESHADERPROC glDeleteShader = nullptr;
PFNGLSHADERSOURCEPROC glShaderSource = nullptr;
PFNGLCOMPILESHADERPROC glCompileShader = nullptr;
PFNGLGETSHADERIVPROC glGetShaderiv = nullptr;
PFNGLGETSHADERINFOLOGPROC glGetShaderInfoLog = nullptr;

PFNGLCREATEPROGRAMPROC glCreateProgram = nullptr;
PFNGLDELETEPROGRAMPROC glDeleteProgram = nullptr;
PFNGLATTACHSHADERPROC glAttachShader = nullptr;
PFNGLLINKPROGRAMPROC glLinkProgram = nullptr;
PFNGLGETPROGRAMIVPROC glGetProgramiv = nullptr;
PFNGLGETPROGRAMINFOLOGPROC glGetProgramInfoLog = nullptr;
PFNGLUSEPROGRAMPROC glUseProgram = nullptr;

PFNGLGETUNIFORMLOCATIONPROC glGetUniformLocation = nullptr;
PFNGLUNIFORM1IPROC glUniform1i = nullptr;
PFNGLUNIFORM1FPROC glUniform1f = nullptr;
PFNGLUNIFORM2FPROC glUniform2f = nullptr;
PFNGLUNIFORM3FPROC glUniform3f = nullptr;
PFNGLUNIFORM4FPROC glUniform4f = nullptr;
PFNGLUNIFORMMATRIX4FVPROC glUniformMatrix4fv = nullptr;

PFNGLGENFRAMEBUFFERSPROC glGenFramebuffers = nullptr;
PFNGLDELETEFRAMEBUFFERSPROC glDeleteFramebuffers = nullptr;
PFNGLBINDFRAMEBUFFERPROC glBindFramebuffer = nullptr;
PFNGLFRAMEBUFFERTEXTURE2DPROC glFramebufferTexture2D = nullptr;
PFNGLFRAMEBUFFERRENDERBUFFERPROC glFramebufferRenderbuffer = nullptr;
PFNGLCHECKFRAMEBUFFERSTATUSPROC glCheckFramebufferStatus = nullptr;
PFNGLBLITFRAMEBUFFERPROC glBlitFramebuffer = nullptr;

PFNGLGENRENDERBUFFERSPROC glGenRenderbuffers = nullptr;
PFNGLDELETERENDERBUFFERSPROC glDeleteRenderbuffers = nullptr;
PFNGLBINDRENDERBUFFERPROC glBindRenderbuffer = nullptr;
PFNGLRENDERBUFFERSTORAGEPROC glRenderbufferStorage = nullptr;
PFNGLACTIVETEXTUREPROC glActiveTexture = nullptr;
PFNGLGENERATEMIPMAPPROC glGenerateMipmap = nullptr;
PFNGLTEXIMAGE3DPROC glTexImage3D = nullptr;
PFNGLGENQUERIESPROC glGenQueries = nullptr;
PFNGLDELETEQUERIESPROC glDeleteQueries = nullptr;
PFNGLBEGINQUERYPROC glBeginQuery = nullptr;
PFNGLENDQUERYPROC glEndQuery = nullptr;
PFNGLGETQUERYOBJECTIVPROC glGetQueryObjectiv = nullptr;
PFNGLGETQUERYOBJECTUI64VPROC glGetQueryObjectui64v = nullptr;
PFNGLDRAWELEMENTSINSTANCEDPROC glDrawElementsInstanced = nullptr;

namespace {

template <typename T>
bool LoadProc(T& fn, const char* name) {
    fn = reinterpret_cast<T>(glfwGetProcAddress(name));
    if (!fn) {
        std::cerr << "[OGE] Failed to load OpenGL function: " << name << '\n';
        return false;
    }
    return true;
}

} // namespace

namespace oge {

bool LoadOpenGLFunctions() {
    bool ok = true;
    ok &= LoadProc(glGenBuffers, "glGenBuffers");
    ok &= LoadProc(glDeleteBuffers, "glDeleteBuffers");
    ok &= LoadProc(glBindBuffer, "glBindBuffer");
    ok &= LoadProc(glBufferData, "glBufferData");
    ok &= LoadProc(glBufferSubData, "glBufferSubData");

    ok &= LoadProc(glGenVertexArrays, "glGenVertexArrays");
    ok &= LoadProc(glDeleteVertexArrays, "glDeleteVertexArrays");
    ok &= LoadProc(glBindVertexArray, "glBindVertexArray");
    ok &= LoadProc(glEnableVertexAttribArray, "glEnableVertexAttribArray");
    ok &= LoadProc(glDisableVertexAttribArray, "glDisableVertexAttribArray");
    ok &= LoadProc(glVertexAttribPointer, "glVertexAttribPointer");
    ok &= LoadProc(glVertexAttribDivisor, "glVertexAttribDivisor");
    ok &= LoadProc(glDrawArraysInstanced, "glDrawArraysInstanced");

    ok &= LoadProc(glCreateShader, "glCreateShader");
    ok &= LoadProc(glDeleteShader, "glDeleteShader");
    ok &= LoadProc(glShaderSource, "glShaderSource");
    ok &= LoadProc(glCompileShader, "glCompileShader");
    ok &= LoadProc(glGetShaderiv, "glGetShaderiv");
    ok &= LoadProc(glGetShaderInfoLog, "glGetShaderInfoLog");

    ok &= LoadProc(glCreateProgram, "glCreateProgram");
    ok &= LoadProc(glDeleteProgram, "glDeleteProgram");
    ok &= LoadProc(glAttachShader, "glAttachShader");
    ok &= LoadProc(glLinkProgram, "glLinkProgram");
    ok &= LoadProc(glGetProgramiv, "glGetProgramiv");
    ok &= LoadProc(glGetProgramInfoLog, "glGetProgramInfoLog");
    ok &= LoadProc(glUseProgram, "glUseProgram");

    ok &= LoadProc(glGetUniformLocation, "glGetUniformLocation");
    ok &= LoadProc(glUniform1i, "glUniform1i");
    ok &= LoadProc(glUniform1f, "glUniform1f");
    ok &= LoadProc(glUniform2f, "glUniform2f");
    ok &= LoadProc(glUniform3f, "glUniform3f");
    ok &= LoadProc(glUniform4f, "glUniform4f");
    ok &= LoadProc(glUniformMatrix4fv, "glUniformMatrix4fv");

    ok &= LoadProc(glGenFramebuffers, "glGenFramebuffers");
    ok &= LoadProc(glDeleteFramebuffers, "glDeleteFramebuffers");
    ok &= LoadProc(glBindFramebuffer, "glBindFramebuffer");
    ok &= LoadProc(glFramebufferTexture2D, "glFramebufferTexture2D");
    ok &= LoadProc(glFramebufferRenderbuffer, "glFramebufferRenderbuffer");
    ok &= LoadProc(glCheckFramebufferStatus, "glCheckFramebufferStatus");
    ok &= LoadProc(glBlitFramebuffer, "glBlitFramebuffer");

    ok &= LoadProc(glGenRenderbuffers, "glGenRenderbuffers");
    ok &= LoadProc(glDeleteRenderbuffers, "glDeleteRenderbuffers");
    ok &= LoadProc(glBindRenderbuffer, "glBindRenderbuffer");
    ok &= LoadProc(glRenderbufferStorage, "glRenderbufferStorage");
    ok &= LoadProc(glActiveTexture, "glActiveTexture");
    ok &= LoadProc(glGenerateMipmap, "glGenerateMipmap");
    ok &= LoadProc(glTexImage3D, "glTexImage3D");
    ok &= LoadProc(glDrawElementsInstanced, "glDrawElementsInstanced");
    // Optional: NOGE measures the GPU time with them for its automatic resolution
    glGenQueries = reinterpret_cast<PFNGLGENQUERIESPROC>(glfwGetProcAddress("glGenQueries"));
    glDeleteQueries = reinterpret_cast<PFNGLDELETEQUERIESPROC>(glfwGetProcAddress("glDeleteQueries"));
    glBeginQuery = reinterpret_cast<PFNGLBEGINQUERYPROC>(glfwGetProcAddress("glBeginQuery"));
    glEndQuery = reinterpret_cast<PFNGLENDQUERYPROC>(glfwGetProcAddress("glEndQuery"));
    glGetQueryObjectiv = reinterpret_cast<PFNGLGETQUERYOBJECTIVPROC>(glfwGetProcAddress("glGetQueryObjectiv"));
    glGetQueryObjectui64v = reinterpret_cast<PFNGLGETQUERYOBJECTUI64VPROC>(glfwGetProcAddress("glGetQueryObjectui64v"));
    return ok;
}

} // namespace oge
