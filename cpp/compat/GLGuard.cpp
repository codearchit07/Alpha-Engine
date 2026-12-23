// =============================================================================
// engine/compat/GLGuard.cpp  —  Null-Safe GL Resource Validation Layer
// =============================================================================

#include "GLGuard.h"
#include "foundation/Profiler.h"
#include <GLES2/gl2.h>
#include <android/log.h>
#include <cstring>
#include <algorithm>

#define TAG  "GLGuard"
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)
#define LOGW(...) Log_write(ANDROID_LOG_WARN, TAG, __VA_ARGS__)
#define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

namespace GLGuard {

// ─────────────────────────────────────────────────────────────────────────────
// Internal state
// ─────────────────────────────────────────────────────────────────────────────
static int g_maxTexSize = 0;

// ─────────────────────────────────────────────────────────────────────────────
// Error utilities
// ─────────────────────────────────────────────────────────────────────────────
void flushErrors() {
    for (int i = 0; i < 32; i++) if (glGetError() == GL_NO_ERROR) break;
}

bool checkError(const char* callSite) {
    GLenum e = glGetError();
    if (e == GL_NO_ERROR) return true;
    const char* es;
    switch (e) {
        case GL_INVALID_ENUM:                  es = "GL_INVALID_ENUM";      break;
        case GL_INVALID_VALUE:                 es = "GL_INVALID_VALUE";     break;
        case GL_INVALID_OPERATION:             es = "GL_INVALID_OPERATION"; break;
        case GL_INVALID_FRAMEBUFFER_OPERATION: es = "GL_INVALID_FBO_OP";    break;
        case GL_OUT_OF_MEMORY:                 es = "GL_OUT_OF_MEMORY";     break;
        default:                               es = "GL_UNKNOWN";           break;
    }
    LOGE("GL error [%s] at %s", es, callSite ? callSite : "?");
    return false;
}

// ─────────────────────────────────────────────────────────────────────────────
// Max texture size  (cached)
// ─────────────────────────────────────────────────────────────────────────────
int getMaxTextureSize() {
    if (g_maxTexSize > 0) return g_maxTexSize;
    flushErrors();
    GLint sz = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &sz);
    g_maxTexSize = (sz > 0) ? (int)sz : 512; // 512 is safe fallback
    LOGI("GL_MAX_TEXTURE_SIZE = %d", g_maxTexSize);
    return g_maxTexSize;
}

int clampTextureDim(int dim) {
    int maxSz = getMaxTextureSize();
    return (dim > maxSz) ? maxSz : dim;
}

// ─────────────────────────────────────────────────────────────────────────────
// Texture
// ─────────────────────────────────────────────────────────────────────────────
GLuint safeGenTexture(const char* debugName) {
    flushErrors();
    GLuint id = 0;
    glGenTextures(1, &id);
    if (!checkError(debugName) || id == 0) {
        LOGE("safeGenTexture FAILED: %s", debugName ? debugName : "?");
        if (id) { glDeleteTextures(1, &id); id = 0; }
        return 0;
    }
    return id;
}

// ─────────────────────────────────────────────────────────────────────────────
// FBO
// ─────────────────────────────────────────────────────────────────────────────
GLuint safeGenFBO(const char* debugName) {
    flushErrors();
    GLuint id = 0;
    glGenFramebuffers(1, &id);
    if (!checkError(debugName) || id == 0) {
        LOGE("safeGenFBO FAILED: %s", debugName ? debugName : "?");
        if (id) { glDeleteFramebuffers(1, &id); id = 0; }
        return 0;
    }
    return id;
}

bool validateFBOComplete(GLuint fbo, const char* debugName) {
    if (!fbo) {
        LOGE("validateFBOComplete: null FBO [%s]", debugName ? debugName : "?");
        return false;
    }
    // restore whatever was bound (NOT blindly 0): the post-effect scene target may be bound when this runs mid-frame
    GLint prevFB = 0; glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFB);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFB);

    if (status == GL_FRAMEBUFFER_COMPLETE) return true;

    const char* statusStr;
    switch (status) {
        case GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT:
            statusStr = "INCOMPLETE_ATTACHMENT"; break;
        case GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT:
            statusStr = "MISSING_ATTACHMENT"; break;
        case GL_FRAMEBUFFER_INCOMPLETE_DIMENSIONS:
            statusStr = "INCOMPLETE_DIMENSIONS"; break;
        case GL_FRAMEBUFFER_UNSUPPORTED:
            statusStr = "UNSUPPORTED"; break;
        default:
            statusStr = "UNKNOWN"; break;
    }
    LOGE("FBO incomplete [%s]: %s (0x%x)",
         debugName ? debugName : "?", statusStr, status);
    return false;
}

// ─────────────────────────────────────────────────────────────────────────────
// Renderbuffer
// ─────────────────────────────────────────────────────────────────────────────
GLuint safeGenRenderbuffer(const char* debugName) {
    flushErrors();
    GLuint id = 0;
    glGenRenderbuffers(1, &id);
    if (!checkError(debugName) || id == 0) {
        LOGE("safeGenRenderbuffer FAILED: %s", debugName ? debugName : "?");
        if (id) { glDeleteRenderbuffers(1, &id); id = 0; }
        return 0;
    }
    return id;
}

// ─────────────────────────────────────────────────────────────────────────────
// Buffer (VBO/IBO/PBO)
// ─────────────────────────────────────────────────────────────────────────────
GLuint safeGenBuffer(const char* debugName) {
    flushErrors();
    GLuint id = 0;
    glGenBuffers(1, &id);
    if (!checkError(debugName) || id == 0) {
        LOGE("safeGenBuffer FAILED: %s", debugName ? debugName : "?");
        if (id) { glDeleteBuffers(1, &id); id = 0; }
        return 0;
    }
    return id;
}

// ─────────────────────────────────────────────────────────────────────────────
// Shader compile
// ─────────────────────────────────────────────────────────────────────────────
GLuint safeCompileShader(GLenum type, const char* src, const char* debugName) {
    if (!src || !src[0]) {
        LOGE("safeCompileShader: null/empty source [%s]", debugName ? debugName : "?");
        return 0;
    }
    flushErrors();

    GLuint sh = glCreateShader(type);
    if (!sh) {
        LOGE("glCreateShader returned 0 [%s]", debugName ? debugName : "?");
        return 0;
    }

    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);

    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048] = {};
        glGetShaderInfoLog(sh, sizeof(log) - 1, nullptr, log);
        LOGE("Shader compile FAILED [%s | %s]:\n%s",
             type == GL_VERTEX_SHADER ? "VERT" : "FRAG",
             debugName ? debugName : "?",
             log);
        glDeleteShader(sh);
        return 0;
    }

    // Paranoia: check for GL errors after compile
    if (!checkError(debugName)) {
        glDeleteShader(sh);
        return 0;
    }

    return sh;
}

// ─────────────────────────────────────────────────────────────────────────────
// Program link
// ─────────────────────────────────────────────────────────────────────────────
GLuint safeLinkProgram(GLuint vs, GLuint fs, const char* debugName) {
    // Always clean up shaders regardless of outcome
    if (!vs || !fs) {
        LOGE("safeLinkProgram: null shader [%s] vs=%u fs=%u",
             debugName ? debugName : "?", vs, fs);
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    flushErrors();

    GLuint prog = glCreateProgram();
    if (!prog) {
        LOGE("glCreateProgram returned 0 [%s]", debugName ? debugName : "?");
        glDeleteShader(vs);
        glDeleteShader(fs);
        return 0;
    }

    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);

    // Shaders can be deleted as soon as they're attached + linked
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048] = {};
        glGetProgramInfoLog(prog, sizeof(log) - 1, nullptr, log);
        LOGE("Program link FAILED [%s]:\n%s", debugName ? debugName : "?", log);
        glDeleteProgram(prog);
        return 0;
    }

    // Validate program (catches driver-specific issues after linking)
    glValidateProgram(prog);
    GLint valid = 0;
    glGetProgramiv(prog, GL_VALIDATE_STATUS, &valid);
    if (!valid) {
        // Non-fatal warning — some drivers fail validation but work fine
        char log[512] = {};
        glGetProgramInfoLog(prog, sizeof(log) - 1, nullptr, log);
        LOGW("Program validate warning [%s]: %s", debugName ? debugName : "?", log);
    }

    if (!checkError(debugName)) {
        glDeleteProgram(prog);
        return 0;
    }

    LOGI("Program linked OK [%s] id=%u", debugName ? debugName : "?", prog);
    return prog;
}

// ─────────────────────────────────────────────────────────────────────────────
// Texture upload validation
// ─────────────────────────────────────────────────────────────────────────────
bool validateTexImage(int w, int h, GLenum format, GLenum type, const char* debugName) {
    int maxSz = getMaxTextureSize();
    if (w <= 0 || h <= 0) {
        LOGE("validateTexImage: invalid dimensions %dx%d [%s]", w, h, debugName ? debugName : "?");
        return false;
    }
    if (w > maxSz || h > maxSz) {
        LOGE("validateTexImage: %dx%d exceeds GL_MAX_TEXTURE_SIZE=%d [%s]",
             w, h, maxSz, debugName ? debugName : "?");
        return false;
    }
    // Basic format sanity
    if (format == 0 || type == 0) {
        LOGE("validateTexImage: invalid format/type [%s]", debugName ? debugName : "?");
        return false;
    }
    return true;
}

GLuint safeUploadTexture(const unsigned char* pixels, int w, int h,
                          GLenum format, GLenum type, const char* debugName) {
    if (!validateTexImage(w, h, format, type, debugName)) return 0;
    if (!pixels) {
        LOGE("safeUploadTexture: null pixel data [%s]", debugName ? debugName : "?");
        return 0;
    }

    // Clamp to driver max
    int cw = clampTextureDim(w);
    int ch = clampTextureDim(h);
    if (cw != w || ch != h) {
        LOGW("safeUploadTexture: clamped %dx%d → %dx%d [%s]", w, h, cw, ch, debugName ? debugName : "?");
        // Note: caller should ideally rescale pixels; here we just upload the original
        // dimensions clamped — this may result in a cropped texture but won't crash.
        w = cw; h = ch;
    }

    GLuint id = safeGenTexture(debugName);
    if (!id) return 0;

    flushErrors();
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S,     GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T,     GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, (GLint)format, w, h, 0, format, type, pixels);
    // A mip chain for anything big enough to be minified (a wall, the ground, the sky seen at a distance): without it every far texel is a cache
    // miss and the texture unit reads far more memory than the pixels need (and the surface shimmers). Small textures (icons) stay as they are.
    if (w >= 32 && h >= 32) {
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    }

    if (!checkError(debugName)) {
        glBindTexture(GL_TEXTURE_2D, 0);
        glDeleteTextures(1, &id);
        LOGE("safeUploadTexture: glTexImage2D failed [%s]", debugName ? debugName : "?");
        return 0;
    }

    glBindTexture(GL_TEXTURE_2D, 0);
    Prof::registerTexture(id, w, h, 4, false);     // profiler: its size counts toward the texture totals
    return id;
}

void safeDeleteProgram(GLuint& id)      { if (id) { glDeleteProgram(id);           id = 0; } }

} // namespace GLGuard
