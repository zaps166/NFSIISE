#pragma once

#include <string>

#include <SDL3/SDL_opengl.h>

namespace nfs::platform {

/* OpenGL entry points used by the Glide backend. Both GL 2.0 and GLES2 are
 * loaded through SDL at runtime, so the executable does not link libGL.
 * On desktop GL 2.0, framebuffer functions fall back to the
 * GL_EXT_framebuffer_object spellings when the core names are unavailable. */
struct GlApi
{
    const GLubyte* (APIENTRY* getString)(GLenum name) = nullptr;
    GLenum (APIENTRY* getError)() = nullptr;
    void (APIENTRY* getIntegerv)(GLenum pname, GLint* params) = nullptr;

    void (APIENTRY* viewport)(GLint x, GLint y, GLsizei width, GLsizei height) = nullptr;
    void (APIENTRY* scissor)(GLint x, GLint y, GLsizei width, GLsizei height) = nullptr;
    void (APIENTRY* clearColor)(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha) = nullptr;
    void (APIENTRY* clearDepth)(GLdouble depth) = nullptr;
    void (APIENTRY* clearDepthf)(GLfloat depth) = nullptr;
    void (APIENTRY* clear)(GLbitfield mask) = nullptr;

    void (APIENTRY* enable)(GLenum cap) = nullptr;
    void (APIENTRY* disable)(GLenum cap) = nullptr;
    void (APIENTRY* blendFunc)(GLenum source, GLenum destination) = nullptr;
    void (APIENTRY* depthMask)(GLboolean flag) = nullptr;
    void (APIENTRY* depthFunc)(GLenum function) = nullptr;
    void (APIENTRY* lineWidth)(GLfloat width) = nullptr;
    void (APIENTRY* pixelStorei)(GLenum pname, GLint parameter) = nullptr;

    void (APIENTRY* drawArrays)(GLenum mode, GLint first, GLsizei count) = nullptr;

    void (APIENTRY* genTextures)(GLsizei count, GLuint* textures) = nullptr;
    void (APIENTRY* deleteTextures)(GLsizei count, const GLuint* textures) = nullptr;
    void (APIENTRY* activeTexture)(GLenum texture) = nullptr;
    void (APIENTRY* bindTexture)(GLenum target, GLuint texture) = nullptr;
    void (APIENTRY* texImage2D)(GLenum target, GLint level, GLint internalFormat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void* pixels) = nullptr;
    void (APIENTRY* texSubImage2D)(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void* pixels) = nullptr;
    void (APIENTRY* texParameteri)(GLenum target, GLenum pname, GLint parameter) = nullptr;

    GLuint (APIENTRY* createShader)(GLenum type) = nullptr;
    void (APIENTRY* shaderSource)(GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length) = nullptr;
    void (APIENTRY* compileShader)(GLuint shader) = nullptr;
    void (APIENTRY* getShaderiv)(GLuint shader, GLenum pname, GLint* params) = nullptr;
    void (APIENTRY* getShaderInfoLog)(GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog) = nullptr;
    void (APIENTRY* deleteShader)(GLuint shader) = nullptr;

    GLuint (APIENTRY* createProgram)() = nullptr;
    void (APIENTRY* attachShader)(GLuint program, GLuint shader) = nullptr;
    void (APIENTRY* linkProgram)(GLuint program) = nullptr;
    void (APIENTRY* getProgramiv)(GLuint program, GLenum pname, GLint* params) = nullptr;
    void (APIENTRY* getProgramInfoLog)(GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog) = nullptr;
    void (APIENTRY* deleteProgram)(GLuint program) = nullptr;
    void (APIENTRY* useProgram)(GLuint program) = nullptr;

    GLint (APIENTRY* getAttribLocation)(GLuint program, const GLchar* name) = nullptr;
    GLint (APIENTRY* getUniformLocation)(GLuint program, const GLchar* name) = nullptr;
    void (APIENTRY* uniform1i)(GLint location, GLint value) = nullptr;
    void (APIENTRY* uniform1f)(GLint location, GLfloat value) = nullptr;
    void (APIENTRY* uniform3f)(GLint location, GLfloat x, GLfloat y, GLfloat z) = nullptr;
    void (APIENTRY* uniformMatrix4fv)(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value) = nullptr;

    void (APIENTRY* vertexAttribPointer)(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer) = nullptr;
    void (APIENTRY* enableVertexAttribArray)(GLuint index) = nullptr;
    void (APIENTRY* disableVertexAttribArray)(GLuint index) = nullptr;

    void (APIENTRY* genFramebuffers)(GLsizei count, GLuint* framebuffers) = nullptr;
    void (APIENTRY* bindFramebuffer)(GLenum target, GLuint framebuffer) = nullptr;
    void (APIENTRY* framebufferTexture2D)(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level) = nullptr;
    void (APIENTRY* genRenderbuffers)(GLsizei count, GLuint* renderbuffers) = nullptr;
    void (APIENTRY* bindRenderbuffer)(GLenum target, GLuint renderbuffer) = nullptr;
    void (APIENTRY* renderbufferStorage)(GLenum target, GLenum internalFormat, GLsizei width, GLsizei height) = nullptr;
    void (APIENTRY* framebufferRenderbuffer)(GLenum target, GLenum attachment, GLenum renderbufferTarget, GLuint renderbuffer) = nullptr;
    GLenum (APIENTRY* checkFramebufferStatus)(GLenum target) = nullptr;
    void (APIENTRY* deleteFramebuffers)(GLsizei count, const GLuint* framebuffers) = nullptr;
    void (APIENTRY* deleteRenderbuffers)(GLsizei count, const GLuint* renderbuffers) = nullptr;

    bool load(std::string& error);
};

}
