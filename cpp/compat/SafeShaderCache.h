// =============================================================================
// engine/compat/SafeShaderCache.h  —  Crash-safe Shader Pipeline
// =============================================================================
// Wraps ProgramCache with:
//   1. Binary support real-test (not just extension string)
//   2. Source-compile fallback if binary restore fails
//   3. Broken compiler detection
//   4. Cache corruption recovery (delete corrupted .bin, recompile)
//   5. Minimal fallback shaders for Tier-0 safe-mode
//
// All compile/link paths go through GLGuard — zero null propagation.
// =============================================================================

#pragma once

#include <GLES2/gl2.h>
#include <string>

#ifndef GL_PROGRAM_BINARY_LENGTH
#define GL_PROGRAM_BINARY_LENGTH 0x8741
#endif

namespace SafeShaderCache {

struct ShaderResult {
    GLuint prog      = 0;
    bool   fromCache = false;   // true if loaded from disk binary cache
    bool   fallback  = false;   // true if source-compiled after binary failure
};

// Initialize — call once after EGL context is ready.
// basePath: writable directory for .bin cache files.
// binaryEnabled: from GPUCompat::getFeatures().shaderCache
void init(const char* basePath, bool binaryEnabled);

// Destroy all programs and clear cache.
void destroy();

// Get or compile a program. Falls back to source-compile if binary fails.
// debugName: shown in logcat / errors.
ShaderResult getProgram(const char* vertSrc, const char* fragSrc,
                        const char* debugName);

// Call after GL context loss — all in-memory handles are invalid.
// Disk cache is preserved; next getProgram() reloads from disk.
void onContextLost();


// Return a pre-built minimal safe vertex shader (Tier-0 fallback).
// Renders position only, no lighting, no textures.
const char* getFallbackVertSrc();

// Return a pre-built minimal safe fragment shader (Tier-0 fallback).
const char* getFallbackFragSrc();

// True if the shader compiler is known broken on this device.
bool isCompilerBroken();

} // namespace SafeShaderCache
