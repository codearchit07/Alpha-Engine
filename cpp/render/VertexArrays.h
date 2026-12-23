#pragma once
// =============================================================================
// render/VertexArrays.h  -  vertex array objects (VAOs) for the static chunk geometry
// =============================================================================
// Without a VAO every chunk draw re-specifies three attribute pointers (position, normal, UV) and re-binds its buffer: ~5 driver calls per
// draw, several hundred draws per frame (the "CPU submit" line of the profiler). A VAO records that layout once, when the chunk is first
// drawn, so a draw is one glBindVertexArray. The attribute slots are pinned by ProgramCache (aPos 0, aNorm 1, aUV 2) so one VAO serves the
// full, static, foliage, prepass and shadow programs alike.
//
// VAOs come from ES 3.0 (or OES_vertex_array_object), loaded with eglGetProcAddress like the other ES3 entry points: the build links
// libGLESv2 alone. Without them VAO_forBatch returns 0 and the caller keeps the old per-draw attribute setup.
#include "render/RenderAPI.h"

namespace VAO {
bool   Available();                                          // entry points found and the attribute slots are the pinned ones
GLuint ForBatch(StaticBatch& b, bool lod);                   // the batch's (LOD) VAO, created on first use; 0 = not available
inline void Unbind();                                        // back to the default VAO (the one all non-VAO code uses)
void   Bind(GLuint vao);
void   DestroyBatch(StaticBatch& b);                         // deletes both VAOs of a batch (call before the buffers go)
}
inline void VAO::Unbind() { Bind(0); }
