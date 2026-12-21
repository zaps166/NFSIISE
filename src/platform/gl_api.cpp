#include "platform/gl_api.hpp"

#include <string>
#include <vector>

#include <SDL3/SDL.h>

namespace nfs::platform {

bool GlApi::load(std::string& error)
{
    std::vector<const char*> missing;

#define NFS_LOAD_GL(field, proc)                                                \
    do                                                                          \
    {                                                                           \
        field = reinterpret_cast<decltype(field)>(SDL_GL_GetProcAddress(proc)); \
        if (field == nullptr)                                                   \
        {                                                                       \
            missing.push_back(proc);                                            \
        }                                                                       \
    } while (false)

    NFS_LOAD_GL(getString, "glGetString");
    NFS_LOAD_GL(getError, "glGetError");
    NFS_LOAD_GL(getIntegerv, "glGetIntegerv");

    NFS_LOAD_GL(viewport, "glViewport");
    NFS_LOAD_GL(scissor, "glScissor");
    NFS_LOAD_GL(clearColor, "glClearColor");
    NFS_LOAD_GL(clear, "glClear");

    NFS_LOAD_GL(enable, "glEnable");
    NFS_LOAD_GL(disable, "glDisable");
    NFS_LOAD_GL(blendFunc, "glBlendFunc");
    NFS_LOAD_GL(depthMask, "glDepthMask");
    NFS_LOAD_GL(depthFunc, "glDepthFunc");
    NFS_LOAD_GL(lineWidth, "glLineWidth");
    NFS_LOAD_GL(pixelStorei, "glPixelStorei");

    NFS_LOAD_GL(drawArrays, "glDrawArrays");

    NFS_LOAD_GL(genTextures, "glGenTextures");
    NFS_LOAD_GL(deleteTextures, "glDeleteTextures");
    NFS_LOAD_GL(activeTexture, "glActiveTexture");
    NFS_LOAD_GL(bindTexture, "glBindTexture");
    NFS_LOAD_GL(texImage2D, "glTexImage2D");
    NFS_LOAD_GL(texSubImage2D, "glTexSubImage2D");
    NFS_LOAD_GL(texParameteri, "glTexParameteri");

    NFS_LOAD_GL(createShader, "glCreateShader");
    NFS_LOAD_GL(shaderSource, "glShaderSource");
    NFS_LOAD_GL(compileShader, "glCompileShader");
    NFS_LOAD_GL(getShaderiv, "glGetShaderiv");
    NFS_LOAD_GL(getShaderInfoLog, "glGetShaderInfoLog");
    NFS_LOAD_GL(deleteShader, "glDeleteShader");

    NFS_LOAD_GL(createProgram, "glCreateProgram");
    NFS_LOAD_GL(attachShader, "glAttachShader");
    NFS_LOAD_GL(linkProgram, "glLinkProgram");
    NFS_LOAD_GL(getProgramiv, "glGetProgramiv");
    NFS_LOAD_GL(getProgramInfoLog, "glGetProgramInfoLog");
    NFS_LOAD_GL(deleteProgram, "glDeleteProgram");
    NFS_LOAD_GL(useProgram, "glUseProgram");

    NFS_LOAD_GL(getAttribLocation, "glGetAttribLocation");
    NFS_LOAD_GL(getUniformLocation, "glGetUniformLocation");
    NFS_LOAD_GL(uniform1i, "glUniform1i");
    NFS_LOAD_GL(uniform1f, "glUniform1f");
    NFS_LOAD_GL(uniform3f, "glUniform3f");
    NFS_LOAD_GL(uniformMatrix4fv, "glUniformMatrix4fv");

    NFS_LOAD_GL(vertexAttribPointer, "glVertexAttribPointer");
    NFS_LOAD_GL(enableVertexAttribArray, "glEnableVertexAttribArray");
    NFS_LOAD_GL(disableVertexAttribArray, "glDisableVertexAttribArray");

#define NFS_LOAD_GL_FRAMEBUFFER(field, coreProc, extProc)                             \
    do                                                                                \
    {                                                                                 \
        field = reinterpret_cast<decltype(field)>(SDL_GL_GetProcAddress(coreProc));   \
        if (field == nullptr)                                                         \
        {                                                                             \
            field = reinterpret_cast<decltype(field)>(SDL_GL_GetProcAddress(extProc)); \
        }                                                                             \
        if (field == nullptr)                                                         \
        {                                                                             \
            missing.push_back(coreProc);                                              \
        }                                                                             \
    } while (false)

    NFS_LOAD_GL_FRAMEBUFFER(genFramebuffers, "glGenFramebuffers", "glGenFramebuffersEXT");
    NFS_LOAD_GL_FRAMEBUFFER(bindFramebuffer, "glBindFramebuffer", "glBindFramebufferEXT");
    NFS_LOAD_GL_FRAMEBUFFER(framebufferTexture2D, "glFramebufferTexture2D", "glFramebufferTexture2DEXT");
    NFS_LOAD_GL_FRAMEBUFFER(genRenderbuffers, "glGenRenderbuffers", "glGenRenderbuffersEXT");
    NFS_LOAD_GL_FRAMEBUFFER(bindRenderbuffer, "glBindRenderbuffer", "glBindRenderbufferEXT");
    NFS_LOAD_GL_FRAMEBUFFER(renderbufferStorage, "glRenderbufferStorage", "glRenderbufferStorageEXT");
    NFS_LOAD_GL_FRAMEBUFFER(framebufferRenderbuffer, "glFramebufferRenderbuffer", "glFramebufferRenderbufferEXT");
    NFS_LOAD_GL_FRAMEBUFFER(checkFramebufferStatus, "glCheckFramebufferStatus", "glCheckFramebufferStatusEXT");
    NFS_LOAD_GL_FRAMEBUFFER(deleteFramebuffers, "glDeleteFramebuffers", "glDeleteFramebuffersEXT");
    NFS_LOAD_GL_FRAMEBUFFER(deleteRenderbuffers, "glDeleteRenderbuffers", "glDeleteRenderbuffersEXT");

#undef NFS_LOAD_GL_FRAMEBUFFER
#undef NFS_LOAD_GL

    /* glClearDepth is desktop-only, glClearDepthf is the ES2 spelling. */
    clearDepth = reinterpret_cast<decltype(clearDepth)>(SDL_GL_GetProcAddress("glClearDepth"));
    clearDepthf = reinterpret_cast<decltype(clearDepthf)>(SDL_GL_GetProcAddress("glClearDepthf"));

    if (!missing.empty())
    {
        error = "missing OpenGL entry points:";
        for (const char* name : missing)
        {
            error += ' ';
            error += name;
        }
        return false;
    }

    return true;
}

}
