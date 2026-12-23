// =============================================================================
// engine/compat/GLGuard.h  —  Null-Safe GL Resource Validation Layer
// =============================================================================
// Every GL resource creation goes through GLGuard before use.
// - NEVER allows a 0/null GL object to propagate silently
// - Logs exact call site of failure
// - Tracks all live GL objects for leak detection
// - Debug macro wrappers replace raw GL calls in debug builds
//
// Usage:
//   GLuint tex = GL_GUARD_TEX(glGenTextures, "player_diffuse");
//   if (!tex) { /* handle gracefully, never crash */ }
//
//   GLuint prog = GL_GUARD_PROG(vs, fs, "main_shader");
//   if (!prog) { /* fall back to wire-mode shader */ }
// =============================================================================

#pragma once

#include <GLES2/gl2.h>
#include <string>
#include <functional>

namespace GLGuard {

// ─────────────────────────────────────────────────────────────────────────────
// Resource validation
// ─────────────────────────────────────────────────────────────────────────────

// Validate texture creation.  Returns 0 on failure (never crashes).
GLuint safeGenTexture(const char* debugName);

// Validate FBO creation and completeness check.
GLuint safeGenFBO(const char* debugName);

// Validate renderbuffer.
GLuint safeGenRenderbuffer(const char* debugName);

// Validate VBO creation and upload.
GLuint safeGenBuffer(const char* debugName);

// Validate shader compilation.  Returns 0 on failure.
GLuint safeCompileShader(GLenum type, const char* src, const char* debugName);

// Validate shader program link.  Returns 0 on failure.
// Cleans up vs/fs shaders regardless of outcome.
GLuint safeLinkProgram(GLuint vs, GLuint fs, const char* debugName);

// Validate framebuffer completeness.  Returns false if incomplete.
bool validateFBOComplete(GLuint fbo, const char* debugName);

// Validate texture upload (checks dimensions, format, error state).
bool validateTexImage(int w, int h, GLenum format, GLenum type, const char* debugName);

// Safe texture upload — validates dimensions, clamps to max texture size,
// uploads and returns GL id. Returns 0 on any failure.
GLuint safeUploadTexture(const unsigned char* pixels, int w, int h,
                          GLenum format, GLenum type, const char* debugName);

// ─────────────────────────────────────────────────────────────────────────────
// GL error wrapper  (call after any raw GL call)
// ─────────────────────────────────────────────────────────────────────────────
bool checkError(const char* callSite);

// Flush all pending errors
void flushErrors();

void safeDeleteProgram(GLuint& id);

// ─────────────────────────────────────────────────────────────────────────────
// Max texture size query (cached, safe)
// ─────────────────────────────────────────────────────────────────────────────
int  getMaxTextureSize();    // cached after first call
int  clampTextureDim(int dim); // clamp to driver-reported max

// ─────────────────────────────────────────────────────────────────────────────
// Convenience macros  (add file/line to debug output automatically)
// ─────────────────────────────────────────────────────────────────────────────
#define GL_GUARD_TEX(name)       ::GLGuard::safeGenTexture(name " @" __FILE__ ":" TOSTRING_(__LINE__))
#define GL_GUARD_FBO(name)       ::GLGuard::safeGenFBO(name " @" __FILE__ ":" TOSTRING_(__LINE__))
#define GL_GUARD_RBO(name)       ::GLGuard::safeGenRenderbuffer(name " @" __FILE__ ":" TOSTRING_(__LINE__))
#define GL_GUARD_BUF(name)       ::GLGuard::safeGenBuffer(name " @" __FILE__ ":" TOSTRING_(__LINE__))
#define GL_GUARD_PROG(vs,fs,name)::GLGuard::safeLinkProgram(vs,fs, name " @" __FILE__ ":" TOSTRING_(__LINE__))
#define GL_GUARD_VERT(src,name)  ::GLGuard::safeCompileShader(GL_VERTEX_SHADER,  src, name)
#define GL_GUARD_FRAG(src,name)  ::GLGuard::safeCompileShader(GL_FRAGMENT_SHADER, src, name)
#define GL_GUARD_CHECK()         ::GLGuard::checkError(__FILE__ ":" TOSTRING_(__LINE__))

#define TOSTRING_(x) TOSTRING2_(x)
#define TOSTRING2_(x) #x

} // namespace GLGuard
