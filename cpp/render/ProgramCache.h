#pragma once
// =============================================================================
// engine/ProgramCache.h  —  Persistent GL program binary cache
// =============================================================================
// Renamed from ShaderCache to avoid colliding with the engine's existing
// engine/ShaderCache.h (which defines ShaderProgram, SHADERS global, etc.).
//
// Uses GL_OES_get_program_binary to save linked shader programs as vendor
// binary blobs to disk.  On the next launch the driver restores the program,
// skipping GLSL parse + compile entirely.
//
// Cache path:
//   <basePath>/cache/ShaderCache/<FNV64(vert+frag)>.bin
//
// Thread safety: NOT thread-safe. Call only from the GL thread.
// =============================================================================

#include <GLES2/gl2.h>
#include <stdint.h>

// Must be called once after the GL context is created.
// basePath: e.g. "/storage/emulated/0/Android/data/com.alpha.naty"
void ProgramCache_init(const char* basePath);

// Compile (or load from disk) a GLSL program.
// Falls back to normal compile if GL_OES_get_program_binary is unavailable.
// Returns 0 on failure.
GLuint ProgramCache_getProgram(const char* vertSrc, const char* fragSrc,
                                const char* debugName = "");

// Called on GL context loss (reinit/onResume).
// Frees in-memory GL handles — disk cache is kept intact.
// Next getProgram() call loads from disk (no recompile).
void ProgramCache_reloadAfterContextLoss();

// Wipe all .bin files from disk (call ONLY when shader source has changed).
// Do NOT call this on normal context loss — it forces a full recompile.
void ProgramCache_invalidateAll();

// Delete all in-memory program handles. Does NOT delete disk files.
void ProgramCache_destroy();

struct ProgramCacheStats { int hits; int misses; int errors; };
