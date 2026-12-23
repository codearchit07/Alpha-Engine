#pragma once
// =============================================================================
// render/SceneVariants.h  -  the scene shader as several compile-time variants
// =============================================================================
// One uber-shader makes every pixel of every mesh pay for every feature (skinning, instancing, specular, the flat-colour mode, a discard that
// switches off early depth rejection). The scene is therefore drawn by separate programs, one source file pair per graphics system:
//   SV_FULL    scene.vert/.frag          everything (characters, weapons, the ground quad, debug): the program the renderer always had
//   SV_STATIC  scene_static.vert/.frag   baked, opaque static chunks: no skinning, no instancing, no model matrix, no specular, no discard
//                                        (early depth / HSR stays on), fog and ambient computed per vertex
//   SV_FOLIAGE scene_foliage.vert/.frag  alpha-tested vegetation (instanced or baked): alpha test FIRST, no specular, no skinning
// Shared GLSL (shadows, tone mapping, point lights) lives in scene_shadow.glsl / scene_lighting.glsl (ShaderSource.h). No #ifdef switches.
// A variant that fails to build is simply not used (SceneVariants_use returns the full program), so a driver problem can never blank the scene.
#include "render/RenderAPI.h"

enum SceneVariantId { SV_FULL = 0, SV_STATIC = 1, SV_FOLIAGE = 2, SV_COUNT = 3 };

struct SceneVariant {
    GLuint prog = 0;
    GLint locMVP = -1, locModel = -1, locTint = -1, locAlphaCut = -1;   // per-draw uniforms (-1: this variant has none)
    GLint locInstanced = -1, locInstPos = -1, locInstRot = -1;           // instancing inputs
    bool  isFull = true;                                                 // true when this is the full program (a failed variant falls back to it)
};

void SceneVariants_build();                                               // right after the full program is linked (before its default uniforms are written)
void SceneVariants_reset();                                               // context loss / re-init: forget every variant
const SceneVariant& SceneVariants_use(int id);                           // makes the variant current (its uniforms brought up to date) and returns its locations
