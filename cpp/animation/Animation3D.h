#pragma once
#include <cstring>
#include <android/asset_manager.h>
#include <GLES2/gl2.h>
#include <cstdlib>   // for malloc, free (C++)

// =============================================================================
// Animation3D.h  —  Skeletal Animation Engine
// =============================================================================
//
// QUICK-START
// ───────────
//   Anim3D::Animator anim;
//   Anim3D::loadSkeleton(mgr, "Player.anim", &anim);   // load skeleton + clips
//   Anim3D::loadClip(&anim, mgr, "Walk.anim");          // add extra clips
//   Anim3D::play(&anim, "Idle");
//
//   // Every frame:
//   Anim3D::updateAnim(&anim, dt);
//   Anim3D::applySkinning(&anim, bindVerts, vertCount, (float*)gpuVerts);
//   // upload gpuVerts to a dynamic GL_DYNAMIC_DRAW VBO → draw as usual
//
// ─────────────────────────────────────────────────────────────────────────────
// WHERE TO GET FREE ANIMATION FILES
// ─────────────────────────────────────────────────────────────────────────────
//
//  ★ BEST SOURCE: Mixamo (mixamo.com) — FREE, no account needed for basic use
//    ─────────────────────────────────────────────────────────────────────────
//    1. Go to https://mixamo.com
//    2. Upload your Player.obj/FBX to auto-rig it (one click)
//    3. Search animations: "Walking", "Running", "Idle", "Jump", "Death"
//    4. Download as FBX for Unity  OR  FBX Binary (.fbx)
//       • "Without Skin" = animation only (small file, good for extra clips)
//       • "With Skin"    = mesh + rig + animation (use for the base file)
//    5. Convert FBX → .anim using the FBX2Anim converter below.
//
//  Other free sources:
//    • Kenney.nl      — CC0 assets, some include FBX rigs
//    • Sketchfab.com  — filter "Animated", "Free", "FBX"
//    • CGTrader.com   — free section, search "walk animation FBX"
//    • OpenGameArt.org — CC0/CC-BY animated characters
//
//  Recommended format: FBX Binary (.fbx)  — widest tool support.
//  Avoid .bvh (no mesh), avoid .dae/Collada (XML bloat).
//
// ─────────────────────────────────────────────────────────────────────────────
// CONVERTING FBX → .anim  (this engine's plain-text format)
// ─────────────────────────────────────────────────────────────────────────────
//
//  Option A — Python script (recommended, free):
//    pip install fbx  (Autodesk FBX SDK Python bindings)
//    python3 fbx2anim.py Player_Walk.fbx Walk.anim
//    (A ready-made fbx2anim.py is provided alongside this engine.)
//
//  Option B — Blender (free, GUI):
//    1. File → Import → FBX
//    2. Run the provided blender_export_anim.py script from the Scripting tab
//    3. Exports Walk.anim directly to your assets folder
//
//  Option C — Write .anim by hand (for procedural/test animations):
//    See FILE FORMAT below.
//
// ─────────────────────────────────────────────────────────────────────────────
// HOW TO PLAY WALKING ANIMATION ON THE PLAYER
// ─────────────────────────────────────────────────────────────────────────────
//
//   // 1. Load
//   Anim3D::Animator playerAnim;
//   Anim3D::loadSkeleton(mgr, "Player.anim",      &playerAnim); // Idle clip inside
//   Anim3D::loadClip    (&playerAnim, mgr, "Walk.anim");        // Walk clip
//   Anim3D::loadClip    (&playerAnim, mgr, "Run.anim");         // Run  clip
//
//   // 2. State machine in your game loop
//   bool isMoving = (nx != 0 || nz != 0);
//   if (isMoving)
//       Anim3D::crossFade(&playerAnim, "Walk", 0.15f); // smooth 150ms blend
//   else
//       Anim3D::crossFade(&playerAnim, "Idle", 0.20f);
//
//   // 3. Update + skin every frame
//   Anim3D::updateAnim(&playerAnim, dt);
//
//   static float skinnedVerts[Anim3D::MAX_SKIN_VERTS * 8];
//   Anim3D::applySkinning(&playerAnim, bindVerts, vertCount, skinnedVerts);
//
//   // 4. Upload to dynamic VBO and draw
//   glBindBuffer(GL_ARRAY_BUFFER, playerDynVBO);
//   glBufferSubData(GL_ARRAY_BUFFER, 0, vertCount*8*sizeof(float), skinnedVerts);
//   glDrawArrays(GL_TRIANGLES, 0, vertCount);
//
// ─────────────────────────────────────────────────────────────────────────────
// .anim FILE FORMAT
// ─────────────────────────────────────────────────────────────────────────────
//
//   # comment
//   skeleton {
//     bone { name: Hips    parent: -1   rest: 0 0 0  0 0 0  1 1 1 }
//     bone { name: Spine   parent: 0    rest: 0 0.5 0  0 0 0  1 1 1 }
//     bone { name: LThigh  parent: 0    rest: -0.1 -0.1 0  0 0 0  1 1 1 }
//     bone { name: RThigh  parent: 0    rest:  0.1 -0.1 0  0 0 0  1 1 1 }
//     ...  (rest = tx ty tz   rx ry rz(degrees)   sx sy sz)
//   }
//
//   clip { name: Walk  loop: true  fps: 30  frames: 40
//     frame { bone: Hips    srt: 0 0 0   0 0 0   1 1 1 }  # frame 0, bone 0
//     frame { bone: Spine   srt: 0 0 0   5 0 0   1 1 1 }  # frame 0, bone 1
//     frame { bone: LThigh  srt: 0 0 0  30 0 0   1 1 1 }  # frame 0, bone 2
//     frame { bone: RThigh  srt: 0 0 0 -30 0 0   1 1 1 }  # frame 0, bone 3
//     frame { bone: Hips    srt: 0 0 0   0 0 0   1 1 1 }  # frame 1, bone 0
//     ...
//   }
//
// =============================================================================

namespace Anim3D {

// ── Limits ────────────────────────────────────────────────────────────────────
static const int MAX_BONES        = 72;  // Mixamo rigs have up to 67 joints (Walking.gltf = 65)
static const int MAX_CLIPS        = 32;
static const int MAX_KEYFRAMES    = 512;
static const int MAX_SKIN_VERTS   = 8192;
static const int WEIGHTS_PER_VERT = 4;

// ── Math types ────────────────────────────────────────────────────────────────
struct Vec3 { float x, y, z; };
struct Quat { float x, y, z, w; };
struct Mat4 { float m[16]; };        // column-major (OpenGL convention)

// ── Bone ─────────────────────────────────────────────────────────────────────
struct Bone {
    char name[64];
    int  parentIdx;   // -1 = root bone
    Vec3 restT;       // bind-pose translation (local parent space)
    Quat restR;       // bind-pose rotation
    Vec3 restS;       // bind-pose scale
    Mat4 invBind;     // inverse bind-pose world matrix (pre-computed)
};

// ── Skeleton ─────────────────────────────────────────────────────────────────
struct Skeleton {
    Bone bones[MAX_BONES];
    int  boneCount;
    // Rotation (xyzw) of the non-bone nodes ABOVE the root bone in the source file
    // (e.g. an "Armature" node). All zero = identity. Used to retarget animations
    // from other files in world space (see loaders/GltfLoader.h).
    float rootAncRot[4];
    Mat4 rootAncTransform; // Full non-bone ancestor world transform
    int  findBone(const char* name) const;
};

// ── Keyframe ─────────────────────────────────────────────────────────────────
struct Keyframe { Vec3 t, s; Quat r; };

// ── AnimClip ─────────────────────────────────────────────────────────────────
// keys[] is heap-allocated: frameCount * boneCount Keyframes.
// Layout: keys[boneIdx * frameCount + frameIdx]
// Use the kf() accessor for safe indexed access.
// Call freeClip() to release the keys buffer.
struct AnimClip {
    char     name[64];
    float    fps;
    int      frameCount;
    bool     loop;
    int      boneCount;          // number of bones this clip covers
    Keyframe* keys;              // heap: [boneCount * frameCount] Keyframes

    // ── Layering (animation.json rig "layers" + clip "layer") ──────────────────
    // -1 = this clip plays on the BASE layer (the old, whole-body behaviour).
    // >= 0 = an index into Animator::layers[] — this clip is meant to be played
    // with Anim3D::playLayer(), affecting only that layer's masked bones.
    int      layerIdx;
    // ── Additive (animation.json clip "additive": true) ────────────────────────
    // The clip's pose is treated as a DELTA from the skeleton's rest pose and
    // ADDED on top of whatever is already posing the bone, instead of replacing
    // it. Meaningful only on an overlay layer (layerIdx >= 0); a base-layer
    // additive clip has nothing to add on top of, so it plays like a normal one.
    bool     additive;

    // ── Blending (animation.json: "blending", "withAnimation", "blendTime") ───
    // A transition A -> B is a smooth cross-fade only if BOTH clips allow it:
    //   * !noBlend                       ("blending": false makes the clip hard-cut)
    //   * withCount == 0, or the other clip's name is in withAnim[]  (empty list = any clip)
    // Otherwise the switch is an instant cut. Zero-initialised = blends with everything.
    bool     noBlend;
    float    blendTime;          // seconds of the fade INTO this clip; <= 0 = caller's default
    int      withCount;          // entries used in withAnim[]
    char     withAnim[8][32];    // clip names this clip may blend with
    bool blendsWith(const char* other) const {
        if (noBlend) return false;
        if (withCount <= 0) return true;
        for (int i = 0; i < withCount && i < 8; i++) if (!strcmp(withAnim[i], other)) return true;
        return false;
    }

    // Accessor: keys[boneIdx][frameIdx]
    Keyframe&       kf(int bone, int frame)       { return keys[bone*frameCount+frame]; }
    const Keyframe& kf(int bone, int frame) const { return keys[bone*frameCount+frame]; }

    // Allocate keys buffer (call once after setting frameCount + boneCount)
    bool allocKeys() {
        keys = (Keyframe*)malloc(sizeof(Keyframe) * (size_t)boneCount * (size_t)frameCount);
        return keys != nullptr;
    }
    void freeKeys() { if(keys){ free(keys); keys=nullptr; } }
};

// ── SkinVertex — vertex in bind pose with skinning weights ────────────────────
struct SkinVertex {
    float x, y, z;                    // bind-pose position
    float nx, ny, nz;                 // bind-pose normal
    float u, v;                       // UV
    int   boneIdx[WEIGHTS_PER_VERT];  // up to 4 bone indices
    float weight [WEIGHTS_PER_VERT];  // corresponding weights (must sum to 1.0)
};

// ── Animator — per-character runtime state ────────────────────────────────────
// ── Overlay layer ────────────────────────────────────────────────────────────
// Configured once (Anim3D::configureLayer, called from engine/AnimationData
// when a rig is applied); played with Anim3D::playLayer / setLayerWeight /
// stopLayer. `included[]` is precomputed per bone from the rig's "boneMask"
// (a bone is included if its name — or any ancestor's — is in the mask).
static const int MAX_ANIM_LAYERS = 3;
struct AnimLayer {
    char  name[24];
    bool  configured;         // this slot has been set up by configureLayer()
    bool  additive;           // false = override masked bones (blended by weight); true = add on top
    bool  included[MAX_BONES];

    int   clipIdx;            // -1 = nothing playing on this layer
    float curTime;
    bool  playing;

    float weight, targetWeight;      // current / target layer influence, 0..1
    bool  weightFading; float weightTime, weightDuration;

    bool  fadeActive; float fadeTime, fadeDuration;   // clip-to-clip transition, within this layer
    bool  poseValid;
    Vec3  poseT[MAX_BONES], poseS[MAX_BONES];  Quat poseR[MAX_BONES];
    Vec3  fromT[MAX_BONES], fromS[MAX_BONES];  Quat fromR[MAX_BONES];
};

struct Animator {
    Skeleton* skeleton;
    AnimClip  clips[MAX_CLIPS];
    int       clipCount;

    int   rigId;         // animation.json rig this animator belongs to (-1 = none); see engine/AnimationData.h
    char  stateName[48]; // last state set with AnimStates::setState ("" = none) — per animator, so several players can share the code
    int   curClip;       // current clip index (-1 = none)
    float curTime;       // seconds into current clip
    bool  playing;
    float playbackSpeed; // 1.0 = normal, 2.0 = double speed, 0.5 = half speed

    int   fadeClip;      // (legacy, unused) clip fading FROM
    float fadeTime;
    float fadeDuration;

    // ── Smooth transitions ────────────────────────────────────────────────────
    // A transition blends FROM a snapshot of the exact pose on screen at the moment
    // of the switch (not from the old clip's frame 0, which popped, and not from a
    // half-faded pose, which also popped when a fade was interrupted).
    bool  poseValid;                 // poseT/S/R hold last frame's final local pose
    bool  fadeActive;                // a transition is in progress
    Vec3  poseT[MAX_BONES], poseS[MAX_BONES];   Quat poseR[MAX_BONES];   // last local pose
    Vec3  fromT[MAX_BONES], fromS[MAX_BONES];   Quat fromR[MAX_BONES];   // snapshot being blended from

    // ── Overlay layers (animation.json rig "layers") ───────────────────────────
    // The BASE layer above is the whole skeleton, always on. Each overlay layer
    // plays a SECOND clip that affects only its masked bones — this is how "Walk +
    // Shoot" or "Jump + Shoot" work: the base plays the locomotion clip, an
    // overlay layer (e.g. "upperBody") plays "Shoot" on the arms/spine only,
    // either overriding those bones (blended by weight) or ADDING to them
    // (additive — see AnimClip::additive).
    AnimLayer layers[MAX_ANIM_LAYERS];

    Mat4  boneWorld[MAX_BONES];   // world-space bone matrices this frame
    Mat4  skinMat  [MAX_BONES];   // boneWorld * invBind  (used by applySkinning)
    Mat4  bindSkin [MAX_BONES];   // skinMat of the rest pose (see computeBindPose) — the "T-pose" matrices
};

// =============================================================================
// PUBLIC API
// =============================================================================

// ── Loading ───────────────────────────────────────────────────────────────────

// Load skeleton + embedded clips from a .anim asset.
// Fills out_animator; returns heap-allocated Skeleton (call freeSkeleton later).
Skeleton* loadSkeleton (AAssetManager* mgr, const char* animFile,
                        Animator* out_animator);

// ── Layering (see AnimLayer above) ──────────────────────────────────────────
// Sets up (or reconfigures) an overlay layer's name/mask/additive flag. `mask`
// lists bone names; a bone is included if it IS one of them or a DESCENDANT of
// one ("upper body" masks usually list one bone, e.g. "Spine1"). Called once
// per node per rig by engine/AnimationData when the rig is applied.
void configureLayer(Animator* an, int layerIdx, const char* name,
                    const char** mask, int maskCount, bool additive);
int  findLayer(Animator* an, const char* name);   // -1 if not configured

// Plays `clipName` on the overlay layer, fading the layer's own clip-to-clip
// transition over `fade` seconds and its weight to `weight` over `weightFade`
// seconds (so it doesn't pop in/out — e.g. raising the gun to fire).
void playLayer(Animator* an, int layerIdx, const char* clipName,
              float fade = 0.1f, float weight = 1.f, float weightFade = 0.12f);
// Fades the layer's influence to `weight` without changing its clip.
void setLayerWeight(Animator* an, int layerIdx, float weight, float fadeTime = 0.12f);
// Fades the layer out (weight -> 0); its last clip keeps sampling while fading.
void stopLayer(Animator* an, int layerIdx, float fadeTime = 0.12f);


// Append additional clips from another .anim file into an existing Animator.
void      loadClip     (Animator* an, AAssetManager* mgr, const char* animFile);

void      freeSkeleton (Skeleton* sk);
void      freeAnimator (Animator* an);   // frees all clip keys buffers

// ── Playback control ──────────────────────────────────────────────────────────

// Initialise animator (call once after loadSkeleton).
void  initAnimator     (Animator* an, Skeleton* sk);

// Fill boneWorld / skinMat / bindSkin from the skeleton's REST pose
// (rest TRS chain * inverse-bind). Call once after the bones + inverse-bind
// matrices are filled in. Lets a skin-only file (no animation) render in its
// bind pose, and gives the Debug panel's T-pose view the right matrices.
void  computeBindPose  (Animator* an);

// Play clip by name. forceRestart = true restarts even if already playing.
void  play             (Animator* an, const char* clipName,
                        bool forceRestart = false);

// Smoothly blend from current clip to clipName over fadeDuration seconds.
void  crossFade        (Animator* an, const char* clipName,
                        float fadeDuration = 0.15f);

void  stopAnim         (Animator* an);   // stop + reset to frame 0


// Set playback speed multiplier (1.0 = normal, 2.0 = 2× fast, -1.0 = reverse).
void  setAnimSpeed     (Animator* an, float speed);

// ── Per-frame update ──────────────────────────────────────────────────────────

// Advance time and recompute all bone matrices. Call once per frame.
void  updateAnim       (Animator* an, float dt);

// ── Skinning ──────────────────────────────────────────────────────────────────

// CPU skinning: transforms srcVerts (bind pose) → outVerts (current pose).
// outVerts layout: x y z  nx ny nz  u v  (8 floats/vertex — matches GPUVert).
// outVerts must hold vertCount * 8 floats.
void  applySkinning    (const Animator* an,
                        const SkinVertex* srcVerts, int vertCount,
                        float* outVerts);

// ── Query ─────────────────────────────────────────────────────────────────────

int         findClip      (const Animator* an, const char* name); // -1 if not found
const char* getCurrentClip(const Animator* an);   // name of playing clip, or ""
float       getAnimTime   (const Animator* an);   // seconds into current clip
float       getAnimLength (const Animator* an);   // total length of current clip (s)
bool        isAnimFinished(const Animator* an);   // true when non-looping clip ended

// Bone query (for IK, attachment points, hit indicators, etc.)
Mat4  getBoneWorldMatrix(const Animator* an, const char* boneName);

// Math helpers (public, useful for IK / attachment code)
Vec3  vec3Add  (Vec3 a, Vec3 b);
Vec3  vec3Scale(Vec3 a, float s);
Vec3  vec3Lerp (Vec3 a, Vec3 b, float t);
Quat  quatMul  (Quat a, Quat b);
Quat  quatNlerp(Quat a, Quat b, float t);
Quat  quatFromEulerDeg(float rx, float ry, float rz);
void  mat4Identity (Mat4* m);
void  mat4Mul      (Mat4* out, const Mat4* a, const Mat4* b);
void  mat4FromSRT  (Mat4* out, Vec3 s, Quat r, Vec3 t);
Quat  quatConj     (Quat q);   // conjugate/inverse of a unit quaternion
Vec3  mat4TransformNormal(const Mat4* m, Vec3 n);

} // namespace Anim3D
