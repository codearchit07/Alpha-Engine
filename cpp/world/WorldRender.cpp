// =============================================================================
// world/WorldRender.cpp  -  render(): the per-frame draw (skybox, culling, batches, nodes)
// (split out of the old world/*.cpp; shared state: WorldInternal.h, public API: World.h)
// =============================================================================
#include "world/WorldInternal.h"
#include <chrono>
#include <vector>
#include <cmath>
#include <algorithm>
#include "render/PostFX.h"
#include "world/LineBuild.h"
#include "world/ParticleDraw.h"
#include "render/GpuProfiler.h"
#include "foundation/Profiler.h"

namespace {
// Mid / far shadow cascade state kept between frames (see the cascade block in the world render)
bool sCoarseHave = false, sMidOn = false, sFarOn = false, sFarHave = false;
int  sCoarseTick = 0;
float sFarCx = 0.f, sFarCz = 0.f;     // where the far map was last rendered around
}

namespace TDWorld {

// =============================================================================
// render  — skybox + frustum cull + backface cull + static batch + lerp interp
// =============================================================================
// GL_DUMP debug tool (writes res://GL_Dump.log on the first rendered frame,
// then auto-opens Android's share sheet — see render/GLStateDump.h). Disabled by
// default: starting it at gDidGLDump=true means every "if (!gDidGLDump)"
// checkpoint below is skipped, so nothing is dumped and nothing is shared.
// Flip to false only when actively debugging a GL issue.
static bool gDidGLDump = true;

// ── Per-frame skinning bookkeeping (see the per-node loop in render()) ───────
static GLuint   gSkinnedVBO[MAX_NODES_BATCHED] = {};   // dynVBO last skinned into, per node index
static unsigned gSkinFrame   = 0;
static float    gPerfSkinMs  = 0.f;   // CPU time in API_updateNodeSkinning (skin + upload submit)
static int      gPerfSkinned = 0;     // nodes actually re-skinned
static float    gPerfFrameMs = 0.f;   // CPU time spent inside render()
static int      gPerfFrames  = 0;

// ── Camera spring arm ───────────────────────────────────────────────────────
// ── Animated-node update pre-pass ──────────────────────────────────────────
// Runs ONCE per frame BEFORE the shadow pass, so the shadow pass and the main
// pass both see the same, current pose (it used to run after the shadow pass,
// which made character shadows lag / use the bind pose).
//
// Animation LOD (distance from the camera, horizontal):
//     < gDbgAnimLod0 (20 m)   every frame        (~60 Hz)
//     < gDbgAnimLod1 (50 m)   every 2nd frame    (~30 Hz)
//     < gDbgAnimLod2 (100 m)  every 6th frame    (~10 Hz)
//     beyond                  pose frozen (no update at all)
// Skipped frames accumulate their dt, so the animation always plays at the
// right SPEED — LOD only lowers the update RATE (time-based, not frame-based).
//
// With GPU skinning active the per-vertex work runs in the vertex shader, so
// the only CPU work left is advancing the clock + bone matrices (updateAnim).
// Without it (old devices / panel switch off) the per-vertex CPU skin +
// upload only runs for nodes that are visible and due this frame.
static float gAnimAccum[MAX_NODES_BATCHED] = {};
static bool  gLastGpuSkin = false;

static void updateAnimatedNodes(float alpha, float camX, float camZ, const FrustumPlane* frustum)
{
    PROF_SCOPE(Prof::CpuAnim);                        // profiler box: animation sampling + skinning + its upload
    const float animDt = gFrameDt * gDbgAnimScale;   // Debug panel: animation speed / freeze
    const bool  gpu    = API_gpuSkinActive();
    if (gpu != gLastGpuSkin) {                        // mode switched: force a fresh CPU skin next time
        for (int i = 0; i < MAX_NODES_BATCHED; i++) gSkinnedVBO[i] = 0;
        gLastGpuSkin = gpu;
    }
    for (int ei = 0; ei < gNodeCount; ei++) {
        Node3D* e = gNodes[ei];
        if (!isVisible(e) || !animatorOf(e)) continue;
        if (meshIndexOf(e) < 0 || meshIndexOf(e) >= gMeshCount) continue;
        API_ensureNodeAnimationGL(e);            // a node a script Instantiate()d gets its GPU buffer here, on the GL thread
        if (gNodeBatched[ei]) continue;

        const bool tracked = ei < MAX_NODES_BATCHED;
        if (tracked) gAnimAccum[ei] += animDt;

        Vector3 rp0 = renderWorldPos(e, alpha);
        float ddx = rp0.x - camX, ddz = rp0.z - camZ;
        float d = sqrtf(ddx*ddx + ddz*ddz);
        if (gDbgDrawDist > 0.f && d > gDbgDrawDist) continue;      // out of draw range: not drawn, not updated

        unsigned every;
        if (!gDbgSkinLod)            every = 1u;
        else if (d < gDbgAnimLod0)   every = 1u;
        else if (d < gDbgAnimLod1)   every = 2u;
        else if (d < gDbgAnimLod2)   every = 6u;
        else                         every = 0u;                   // frozen

        bool vis   = API_isNodeVisible(meshIndexOf(e), rp0.x, rp0.y, rp0.z,
                                       e->transform.scale.x, e->transform.scale.y, e->transform.scale.z, frustum);
        bool fresh = !gpu && (!tracked || (gSkinnedVBO[ei] != dynVBOOf(e)));   // CPU buffer never filled yet
        bool due   = (every != 0u) && (((gSkinFrame + (unsigned)ei) % every) == 0u);
        if (!due && !(fresh && vis)) continue;

        float dtAcc = tracked ? gAnimAccum[ei] : animDt;
        if (tracked) gAnimAccum[ei] = 0.f;
        bool doSkin = !gpu && vis;                                  // per-vertex CPU work only when needed
        auto t0 = std::chrono::steady_clock::now();
        API_updateNodeSkinning(e, dtAcc, doSkin);
        gPerfSkinMs += std::chrono::duration<float, std::milli>(
                           std::chrono::steady_clock::now() - t0).count();
        if (doSkin) { if (tracked) gSkinnedVBO[ei] = dynVBOOf(e); gPerfSkinned++; }
    }
}

// ── Debug: collider wireframes ([Debug] draw-colliders) ──────────────────────────────────────────────────────────────
namespace {
void wireSeg(std::vector<float>& v, const Vector3& a, const Vector3& b) {
    v.push_back(a.x); v.push_back(a.y); v.push_back(a.z);
    v.push_back(b.x); v.push_back(b.y); v.push_back(b.z);
}
void wireBox(std::vector<float>& v, const Vector3& mn, const Vector3& mx) {
    const Vector3 c[8] = { {mn.x,mn.y,mn.z},{mx.x,mn.y,mn.z},{mx.x,mn.y,mx.z},{mn.x,mn.y,mx.z},
                           {mn.x,mx.y,mn.z},{mx.x,mx.y,mn.z},{mx.x,mx.y,mx.z},{mn.x,mx.y,mx.z} };
    for (int i = 0; i < 4; i++) { wireSeg(v, c[i], c[(i+1)%4]); wireSeg(v, c[4+i], c[4+(i+1)%4]); wireSeg(v, c[i], c[4+i]); }
}
// a circle of `r` around `c` in the plane spanned by the unit vectors u, w
void wireCircle(std::vector<float>& v, const Vector3& c, const Vector3& u, const Vector3& w, float r, int segs = 20, float a0 = 0.f, float a1 = 6.2831853f) {
    Vector3 prev = c + u * (cosf(a0) * r) + w * (sinf(a0) * r);
    for (int i = 1; i <= segs; i++) {
        const float a = a0 + (a1 - a0) * (float)i / (float)segs;
        const Vector3 p = c + u * (cosf(a) * r) + w * (sinf(a) * r);
        wireSeg(v, prev, p); prev = p;
    }
}
// Every collider of every node, exactly as the physics tests it (ColliderShapes.cpp): boxes / spheres / capsules where the node is (a bone
// collider follows its bone), mesh colliders as their real world triangles. `onlyHitboxes`: just the colliders on bones (head / body), Settings > Show Hitboxes.
void drawColliderWireframes(const float* VP, float alpha, bool onlyHitboxes) {
    static std::vector<float> box, sph, cap, trg, msh, hit;   // one batch (and one draw call) per colour; reused every frame
    box.clear(); sph.clear(); cap.clear(); trg.clear(); hit.clear();       // msh is kept between frames (see below)
    for (int ni = 0; ni < gNodeCount; ni++) {
        const Node3D* n = gNodes[ni];
        const Collision3D* cn = as<Collision3D>(n);
        if (!cn || !cn->hasCollider || !cn->collider.enabled || n->inactive) continue;
        const Collider& c = cn->collider;
        if (onlyHitboxes && !onBone(n)) continue;
        if (c.shape == ColliderShape::Mesh) continue;                       // its triangles are drawn below
        ColliderWorld w;
        if (!colliderWorld(n, true, alpha, w)) continue;
        std::vector<float>& out = onBone(n) ? hit : c.isTrigger ? trg : c.shape == ColliderShape::Box ? box : c.shape == ColliderShape::Sphere ? sph : cap;
        switch (c.shape) {
        case ColliderShape::Sphere:
            wireCircle(out, w.a, Vector3::Right(), Vector3::Up(),   w.radius);
            wireCircle(out, w.a, Vector3::Right(), Vector3::Back(), w.radius);
            wireCircle(out, w.a, Vector3::Up(),    Vector3::Back(), w.radius);
            break;
        case ColliderShape::Capsule: {
            Vector3 ax = w.b - w.a; const float len = ax.Magnitude();
            ax = len > 1e-5f ? ax * (1.f / len) : Vector3::Up();             // the capsule's own axis (a bone capsule leans with its bone)
            Vector3 u = Vector3::Cross(ax, Vector3::Right()); if (u.SqrMagnitude() < 1e-4f) u = Vector3::Cross(ax, Vector3::Up());
            u = u * (1.f / u.Magnitude());
            const Vector3 v = Vector3::Cross(ax, u);
            const float r = w.radius, pi = 3.1415927f;
            wireCircle(out, w.a, u, v, r); wireCircle(out, w.b, u, v, r);                      // the two end rings
            wireSeg(out, w.a + u * r, w.b + u * r); wireSeg(out, w.a - u * r, w.b - u * r);    // the sides
            wireSeg(out, w.a + v * r, w.b + v * r); wireSeg(out, w.a - v * r, w.b - v * r);
            wireCircle(out, w.b, u, ax, r, 10, 0.f, pi);  wireCircle(out, w.b, v, ax, r, 10, 0.f, pi);    // the two domes
            wireCircle(out, w.a, u, ax, r, 10, pi, 2*pi); wireCircle(out, w.a, v, ax, r, 10, pi, 2*pi);
            break;
        }
        default: wireBox(out, w.boxMin, w.boxMax); break;
        }
    }
    bool meshChanged = false;
    if (!onlyHitboxes) {                                                    // the real collision triangles of every MeshCollider3D (static: rebuilt only when the cache is)
        static unsigned sMeshGen = ~0u;
        const unsigned gen = debugWorldTrisGeneration();
        if (gen != sMeshGen) {
            sMeshGen = gen; meshChanged = true;
            msh.clear();
            int cnt = 0; const ColTri* tris = debugWorldTris(cnt);
            if (cnt > 40000) cnt = 40000;                                   // a debug view, not a profiler: cap the line count
            msh.reserve((size_t)cnt * 18);
            for (int i = 0; i < cnt; i++) { wireSeg(msh, tris[i].a, tris[i].b); wireSeg(msh, tris[i].b, tris[i].c); wireSeg(msh, tris[i].c, tris[i].a); }
        }
    }
    API_drawDebugWireLines(box.data(), (int)box.size() / 3, 0.2f, 1.0f, 0.3f, VP);   // box: green
    API_drawDebugWireLines(sph.data(), (int)sph.size() / 3, 0.3f, 0.8f, 1.0f, VP);   // sphere: cyan
    API_drawDebugWireLines(cap.data(), (int)cap.size() / 3, 1.0f, 0.55f, 0.1f, VP);  // capsule: orange
    if (!onlyHitboxes) API_drawDebugWireLinesStatic(msh.data(), (int)msh.size() / 3, 0.8f, 0.3f, 1.0f, VP, meshChanged);   // mesh collision triangles: purple
    API_drawDebugWireLines(trg.data(), (int)trg.size() / 3, 1.0f, 0.95f, 0.2f, VP);  // triggers: yellow
    API_drawDebugWireLines(hit.data(), (int)hit.size() / 3, 1.0f, 0.2f, 0.2f, VP);   // hitboxes (head / body on a bone): red
}
} // namespace

// Conservative view test of a node, made BEFORE any per-node work (bone packing, VBO lookup, matrices, uniforms, draw call): a bounding sphere
// around the node's origin that holds its mesh box at any yaw / pitch (the box centre's offset + its half diagonal, times the largest scale).
// An animated mesh gets a metre more, since its limbs leave the rest-pose box. True = outside the view: the caller returns at once.
static bool nodeOutsideView(const Node3D* e, const Vector3& rp, const FrustumPlane* frustum, bool animated)
{
    if (!frustum) return false;
    const int mi = meshIndexOf(e);
    if (mi < 0 || mi >= gMeshCount) return false;
    const Mesh& m = gMeshes[mi];
    const float sx = fabsf(e->transform.scale.x), sy = fabsf(e->transform.scale.y), sz = fabsf(e->transform.scale.z);
    const float smax = std::max(sx, std::max(sy, sz));
    const float cx = (m.aabbMin.x + m.aabbMax.x) * 0.5f * sx, cy = (m.aabbMin.y + m.aabbMax.y) * 0.5f * sy, cz = (m.aabbMin.z + m.aabbMax.z) * 0.5f * sz;
    const float hx = (m.aabbMax.x - m.aabbMin.x) * 0.5f, hy = (m.aabbMax.y - m.aabbMin.y) * 0.5f, hz = (m.aabbMax.z - m.aabbMin.z) * 0.5f;
    const float r = sqrtf(cx * cx + cy * cy + cz * cz) + sqrtf(hx * hx + hy * hy + hz * hz) * smax + (animated ? 1.2f : 0.2f);
    return !API_sphereInFrustum(frustum, rp.x, rp.y, rp.z, r);
}

void render()
{
    PROF_SCOPE(Prof::CpuScene);                       // profiler box: the whole 3D render (shadow and anim are parts of it)
    if (!API_gProg) return;
    const auto perfT0 = std::chrono::steady_clock::now();
    ++gSkinFrame;
    // 3D scene size: the screen, or the smaller offscreen target when engine_config.toml render.resolutionScale < 1
    const int vw = PostFX::SceneW() > 0 ? PostFX::SceneW() : gW, vh = PostFX::SceneH() > 0 ? PostFX::SceneH() : gH;
    glViewport(0,0,vw,vh);
    const float alpha = GetInterpolationAlpha();

    // ── Camera eye ────────────────────────────────────────────────────────────
    Camera* cam = gActiveCam;
    float ex=0.f, ey=1.f, ez=2.f, tgtX=0.f, tgtY=0.f, tgtZ=0.f;
    if (cam) {
        // The eye IS the Camera3D node: its world position = its parent's (the player's) interpolated position + its local
        // offset, so the camera is rigidly locked to the player and cannot drift or snap against it.
        // The view direction is the camera's yaw/pitch (set by Camera.gs), so what you see is exactly where shots go.
        Vector3 se(cam->eyeX, cam->eyeY, cam->eyeZ);
        if (gCameraNode) se = renderWorldPos(gCameraNode, alpha);
        ex=se.x; ey=se.y; ez=se.z;
        tgtX = ex + sinf(cam->yaw)*cosf(cam->pitch);
        tgtY = ey - sinf(cam->pitch);
        tgtZ = ez - cosf(cam->yaw)*cosf(cam->pitch);
        cam->eyeX=ex; cam->eyeY=ey; cam->eyeZ=ez;
    }

    float P[16],V[16],VP[16];
    matPerspective(P, cam?cam->fov:0.80f, (float)gW/(float)gH, 0.15f, 300.f);   // near 0.15 / far 300: ~1.5x the depth precision (z-fighting shimmer on overlapping surfaces)
    matLookAt(V, ex,ey,ez, tgtX,tgtY,tgtZ);
    if (cam && cam->roll != 0.f) {                       // the recoil twitch: roll the view about its own axis (a rotation in view space, before the projection)
        const float cr = cosf(cam->roll), sr = sinf(cam->roll);
        const float R[16] = { cr, sr, 0.f, 0.f,  -sr, cr, 0.f, 0.f,  0.f, 0.f, 1.f, 0.f,  0.f, 0.f, 0.f, 1.f };
        float VR[16];
        matMul(VR, R, V);
        for (int i = 0; i < 16; i++) V[i] = VR[i];
    }
    matMul(VP,P,V);

    FrustumPlane frustum[6];
    if (!gDidGLDump) dump3DState("01 - BEFORE SHADOW PASS");
    API_extractFrustum(VP, frustum);

    // Skin animated nodes first: the shadow pass below and the main pass
    // further down both draw the resulting per-node buffers.
    updateAnimatedNodes(alpha, ex, ez, frustum);

    // ── Shadow pass — render depth map from sun before scene draw ─────────────
    // DYNAMIC-PER-DEVICE FIX: previously this only checked the static
    // engine_config.toml flags, so every device ran the same shadow path regardless
    // of whether its GPU actually probed as capable of it. GPUCompat
    // already runs a real runtime FBO/depth-texture capability probe per
    // device on boot (see compat/GPUCompat.cpp) and exposes the result via
    // getFeatures().shadows — but until now nothing in the renderer read
    // that result. We now AND it in, so a device the probe found broken
    // for shadows (e.g. brokenFBOAttach/brokenDepthTexture drivers) falls
    // back safely instead of running a shadow path never validated on it.
    const uint64_t profShadowT0 = Prof::nowNs();
    bool profShadowRan = false;
    if (gSettings.shadow.enabled && gSettings.render.shadowEnabled &&
        GPUCompat::isFeatureEnabled("shadows")) {
        profShadowRan = true;
        Prof::setPass(Prof::Pass::Shadow);            // draw calls / fill from here to the end of the shadow block are the shadow passes'
        GpuProf::segment(Prof::GpuShadow);
        // Upload shadow parameters from engine_config.toml every frame so they can be
        // hot-reloaded at runtime (strength, bias, pcfRadius).
        float sunDir[3] = {
            gLightData.dirDir[0],
            gLightData.dirDir[1],
            gLightData.dirDir[2]
        };

        // Shadow frustum centre: follow the PLAYER position so the shadow
        // ortho frustum travels with the player and covers everything nearby.
        // The previous static-scene-average meant the frustum stayed fixed in
        // world space; as the player moved away the shadow data became stale
        // and ghosting / missing shadows occurred.
        float pcx = 0.f, pcy = 0.f, pcz = 0.f;
        if (gPlayerNode) {
            Vector3 pp = must<Collision3D>(gPlayerNode).body.GetRenderPosition(alpha);
            pcx = pp.x; pcy = pp.y; pcz = pp.z;
        }

        float shadowR = gSettings.loaded ? gSettings.shadow.radius : 28.f;
        if (shadowR < 14.f) shadowR = 14.f;
        // Upload shadow parameters every frame (live-tunable from the Debug panel).
        // Bias is configured in WORLD units and converted to the normalised
        // light-depth units the shader compares in: depth range = shadowR*5.
        // (The old normalised 0.003 was ~0.42 m at the default radius: a
        // visible gap between an object and its shadow.)
        API_setShadowParams(gSettings.shadow.strength,
                            gSettings.shadow.biasMeters / (shadowR * 5.f),
                            gSettings.shadow.pcfRadius,
                            gSettings.shadow.ambientFill);
        // The shadow map is re-rendered every `updateEvery`-th frame (engine_config.toml [Shadow]; the default 1 = every frame, in step
        // with the scene, so moving shadows never lag). Above 1 the frames in between reuse the last map AND its light matrix.
        static int sShadowTick = 0; static bool sShadowHave = false;
        const int every = gSettings.shadow.updateEvery > 1 ? gSettings.shadow.updateEvery : 1;
        const bool updateShadow = !sShadowHave || every <= 1 || (sShadowTick++ % every) == 0;
        sShadowHave = true;
        if (updateShadow) {
        API_setShadowCentre(pcx, pcy, pcz);
        API_buildLightVP(sunDir, shadowR);

        API_beginShadowPass();

        // Static world geometry: the baked chunks that touch the shadow area (see render/StaticBatching.cpp)
        API_drawStaticBatchesShadow(pcx, pcz, shadowR * 1.15f);

        // Everything that is not in a batch: players, enemies, attached props, unbatched statics
        for (int ei=0; ei<gNodeCount; ei++) {
            Node3D* e = gNodes[ei];
            if (!isVisible(e) || meshIndexOf(e)<0) continue;
            if (gNodeBatched[ei]) continue;
            { float AM[16];
              if (onBone(e) && !animatorOf(e) && nodeAttachMatrix(e, true, alpha, AM)) { API_drawNodeShadowMat(meshIndexOf(e), AM); continue; }
              if (!animatorOf(e) && (fabsf(e->transform.rotation.x) > 0.01f || fabsf(e->transform.rotation.z) > 0.01f)) {
                  Vector3 sp = renderWorldPos(e, alpha), sr = renderWorldRot(e, alpha);
                  nodeModelMatrix(e, sp, sr.y, AM); API_drawNodeShadowMat(meshIndexOf(e), AM); continue; } }
            Vector3 rp = renderWorldPos(e, alpha);
            Vector3 rr = renderWorldRot(e, alpha);
            if (gDbgShadowCull || gDbgDrawDist > 0.f) {
                // A caster can only affect the near map if it (or the shadow it
                // throws, up to ~1.3x its height along the ground) reaches it.
                const Mesh* sm = &gMeshes[meshIndexOf(e)];
                float sx_ = (sm->aabbMax.x - sm->aabbMin.x) * e->transform.scale.x;
                float sz_ = (sm->aabbMax.z - sm->aabbMin.z) * e->transform.scale.z;
                float sh_ = (sm->aabbMax.y - sm->aabbMin.y) * e->transform.scale.y;
                float reach = 0.5f*(fabsf(sx_) + fabsf(sz_)) + 1.3f*sh_;      // L1 bound of the footprint half-diagonal: conservative, no sqrt
                float qx = rp.x - pcx, qz = rp.z - pcz, dd2 = qx*qx + qz*qz;
                { const float lim = shadowR*1.5f + reach; if (gDbgShadowCull && dd2 > lim*lim) continue; }
                { const float lim = gDbgDrawDist + reach; if (gDbgDrawDist > 0.f && animatorOf(e) && dd2 > lim*lim) continue; }
            }
            int sbv = 0;
            const float* sb = (animatorOf(e) && API_gpuSkinActive()) ? API_packNodeBones(e, &sbv) : nullptr;
            API_drawNodeShadow(meshIndexOf(e), rp.x, rp.y, rp.z, rr.y,
                               e->transform.scale.x, e->transform.scale.y, e->transform.scale.z,
                               animatorOf(e) ? API_getNodeDrawVBO(e) : 0,   // shadow = the pose you actually see
                               sb, sbv);
        }


        API_endShadowPass(vw, vh);
        } else {
            API_rebindShadowMaps();     // reuse last frame's map: it only has to be bound again
        }   // updateShadow
        if (!gDidGLDump) dump3DState("02 - AFTER SHADOW PASS");

        // ── Mid and far cascades (the near map above + these two = the cascaded shadow map) ─────────────────────────
        // Same sun, same centre (the player). The scene shader uses the near map where it covers, the mid map beyond it and
        // the far map beyond that (engine_config.toml [Shadow] radius / midRadius / farRadius, each with its own resolution
        // and bias), cross-fading at the borders. The mid map is re-rendered on the same cadence as the near map (it keeps its own light
        // matrix in between) and animated nodes cast into it and into the near map; the far map is statics only and is re-rendered
        // when the player has walked away from its centre (below).
        const int coarseEvery = every;     // the mid map carries the animated casters too, so it follows the same cadence as the near map (no lag)
        const bool updateCoarse = !sCoarseHave || coarseEvery <= 1 || (sCoarseTick++ % coarseEvery) == 0;
        sCoarseHave = true;
        if (updateCoarse) {
            sMidOn = false;
            if (API_hasMidShadow() && gDbgMidShadow) {
                API_buildLightVPMid(sunDir);
                if (API_beginShadowPassMid()) {
                    const float midR = API_getMidShadowRadius() + 15.f;   // + margin for large props
                    for (int ei=0; ei<gNodeCount; ei++) {
                        Node3D* e = gNodes[ei];
                        if (!isVisible(e) || meshIndexOf(e)<0) continue;
                        if (gNodeBatched[ei] || onBone(e)) continue;     // batched statics are drawn below
                        Vector3 rp = renderWorldPos(e, alpha);
                        float ddx = rp.x - pcx, ddz = rp.z - pcz;
                        if (ddx*ddx + ddz*ddz > midR*midR) continue;
                        Vector3 rr = renderWorldRot(e, alpha);
                        int sbv = 0;
                        const float* sb = (animatorOf(e) && API_gpuSkinActive()) ? API_packNodeBones(e, &sbv) : nullptr;
                        API_drawNodeShadow(meshIndexOf(e), rp.x, rp.y, rp.z, rr.y,
                                           e->transform.scale.x, e->transform.scale.y, e->transform.scale.z,
                                           animatorOf(e) ? API_getNodeDrawVBO(e) : 0, sb, sbv);
                    }
                    API_drawStaticBatchesShadow(pcx, pcz, midR);
                    API_endShadowPassMid(vw, vh);
                    sMidOn = true;
                }
            }
        } else {
            API_rebindShadowMaps();     // not re-rendered this frame: the maps only have to be bound again
        }
        API_rebindShadowMaps();         // a pass above may have left another texture on a shadow unit: the scene shader reads units 1-3
        // FAR map: static casters only, so it is not re-rendered on a timer: only when the player has walked a fifth of its radius away from
        // where it was rendered (standing still or strolling = no cost). It keeps its own light matrix in between, and the near map (radius
        // 44 here) always covers the ground in front of the player, so the far map's shifted centre never shows.
        if (API_hasFarShadow() && gDbgFarShadow) {
            const float fdx = pcx - sFarCx, fdz = pcz - sFarCz;
            const float reRender = API_getFarShadowRadius() * 0.2f;
            if (!sFarHave || fdx*fdx + fdz*fdz > reRender*reRender) {
                sFarOn = false;
                API_buildLightVPFar(sunDir);
                if (API_beginShadowPassFar()) {
                    const float farR = API_getFarShadowRadius() + 25.f;   // + margin for large props
                    for (int ei=0; ei<gNodeCount; ei++) {
                        Node3D* e = gNodes[ei];
                        if (!isVisible(e) || meshIndexOf(e)<0 || animatorOf(e)) continue;
                        if (gNodeBatched[ei] || onBone(e)) continue;     // batched statics are drawn below
                        Vector3 rp = renderWorldPos(e, alpha);
                        float ddx = rp.x - pcx, ddz = rp.z - pcz;
                        if (ddx*ddx + ddz*ddz > farR*farR) continue;
                        Vector3 rr = renderWorldRot(e, alpha);
                        API_drawNodeShadow(meshIndexOf(e), rp.x, rp.y, rp.z, rr.y,
                                           e->transform.scale.x, e->transform.scale.y, e->transform.scale.z);
                    }
                    API_drawStaticBatchesShadow(pcx, pcz, farR);
                    API_endShadowPassFar(vw, vh);
                    sFarOn = true;
                    sFarHave = true;
                    sFarCx = pcx;
                    sFarCz = pcz;
                }
            }
        } else {
            sFarOn = false;
            sFarHave = false;
        }
        API_setMidShadowActive(sMidOn);
        API_setFarShadowActive(sFarOn);
    } else {
        API_setFarShadowActive(false);   // shadow pass skipped: never sample a stale far map
        API_setMidShadowActive(false);
        sCoarseHave = false;             // the mid / far maps are re-rendered as soon as shadows are back on
        sFarHave = false;
    }
    if (profShadowRan) Prof::addCpuNs(Prof::CpuShadow, Prof::nowNs() - profShadowT0);
    Prof::setPass(Prof::Pass::Scene);
    GpuProf::segment(Prof::GpuScene);

    // ── Skydome — draw FIRST, before API_beginDraw sets scene GL state ────────
    // (the sky is drawn after the opaque scene, below: it then shades only the pixels nothing else covers)
    if (!gDidGLDump) dump3DState("03 - AFTER SKYBOX");

    // ── Scene shader setup ────────────────────────────────────────────────────
    API_beginDraw(P, V);
    if (!gDidGLDump) dump3DState("04 - AFTER API_BEGIN_DRAW");
    API_uploadLightVP();   // upload gLightVP to uLightVP uniform for PCF shadows

    // Static batches (pre-baked world geometry, one draw per texture)
    API_drawStaticBatches(VP, frustum, ex, ey, ez);
    API_drawFoliage(VP, frustum, ex, ey, ez);       // instanced vegetation: after the opaque chunks (their depth already rejects hidden plants)
    if (!gDidGLDump) dump3DState("05 - BEFORE CHARACTER NODES");

    // ── Per-node: players, enemies, unbatched statics ─────────────────────────
    for (int ei=0;ei<gNodeCount;ei++) {
        Node3D* e=gNodes[ei];
        if (!isVisible(e)) continue;
        if (meshIndexOf(e)<0||meshIndexOf(e)>=gMeshCount) continue;
        if (gNodeBatched[ei]) continue;   // already in static batch

        // A node on a bone (the weapon in the hand): drawn with the full bone * local matrix, so it follows the hand's rotation too.
        if (onBone(e) && !animatorOf(e)) {
            float AM[16];
            if (nodeAttachMatrix(e, true, alpha, AM)) { API_drawNodeMat(meshIndexOf(e), AM, V, P, frustum); continue; }
        }

        // Nodes with their own animator (API_initNodeAnimation, see loadMesh()) were already advanced and re-skinned
        // in updateAnimatedNodes() with the real frame delta; the script picks the clip (Anim.* from the script).
        // Nodes without one (static props) fall back to the shared mesh path below.
        Vector3 rp=renderWorldPos(e, alpha);
        // Culled = out of the loop right here, before any of the work below.
        if (nodeOutsideView(e, rp, frustum, animatorOf(e) != nullptr)) continue;

        GLuint nodeVBO = 0;
        const float* gpuBones = nullptr; int gpuBoneVecs = 0;
        if (animatorOf(e)) {
            // Already advanced (and CPU-skinned, if not on the GPU) in updateAnimatedNodes().
            if (gDbgDrawDist > 0.f) {
                float qx = rp.x - ex, qz = rp.z - ez;
                if (qx*qx + qz*qz > gDbgDrawDist*gDbgDrawDist) continue;
            }
            if (API_gpuSkinActive()) gpuBones = API_packNodeBones(e, &gpuBoneVecs);
            nodeVBO = API_getNodeDrawVBO(e);
        } else {
            Mesh* m=&gMeshes[meshIndexOf(e)];
            if (m->animator && m->skinVerts && m->dynVBO) {
                API_updateMeshSkinning(meshIndexOf(e), 0.f);
            }
        }

        Vector3 rr=renderWorldRot(e, alpha);

        // FIX: Always use rp.y as the render Y position.
        // The old code passed 0.f for non-player / non-enemy nodes, which
        // caused any node that moved vertically (or was loaded at a non-zero Y)
        // to render at ground level.
        float ry = rp.y;

        // Rotation x / z (a tilted prop) needs the full matrix; API_drawNode only knows yaw.
        if (!animatorOf(e) && (fabsf(e->transform.rotation.x) > 0.01f || fabsf(e->transform.rotation.z) > 0.01f)) {
            float NM[16]; nodeModelMatrix(e, rp, rr.y, NM);
            API_drawNodeMat(meshIndexOf(e), NM, V, P, frustum);
            continue;
        }

        if (animatorOf(e)) Prof::countSkinnedDraw();
        float outlineBuf[4];
        const float* outline = nullptr;
        if (const Mesh3D* om = as<Mesh3D>(e)) {
            if (om->outlineWidth > 0.f) {
                outlineBuf[0] = om->outlineRGB[0]; outlineBuf[1] = om->outlineRGB[1]; outlineBuf[2] = om->outlineRGB[2]; outlineBuf[3] = om->outlineWidth;
                outline = outlineBuf;
            }
        }
        API_drawNode(meshIndexOf(e), rp.x, ry, rp.z, rr.y,
                     e->transform.scale.x, e->transform.scale.y, e->transform.scale.z,
                     charHealth(e), VP, V, P, frustum, nodeVBO,
                     gpuBones, gpuBoneVecs, outline);
    }
    // SKY, LAST. The dome writes depth 1.0 (gl_Position = p.xyww) and is drawn with a LEQUAL depth test and no depth write, so every pixel
    // already covered by terrain, trees or characters fails the early depth test and never runs the sky shader (atan / asin / pow per pixel).
    // Drawn first, as before, it shaded the whole screen and was then overwritten. Blended effects (lines, particles) come after it.
    {
        float Vsky[16]; memcpy(Vsky, V, sizeof(V));
        Vsky[12]=0.f; Vsky[13]=0.f; Vsky[14]=0.f;         // VP with the translation zeroed: the dome is infinitely far away
        float VPsky[16]; matMul(VPsky, P, Vsky);
        if (gSettings.render.skyboxEnabled) API_drawSkybox(VPsky);   // engine_config.toml render.skyboxEnabled / Debug panel
    }
    if (!gDidGLDump) dump3DState("06 - AFTER CHARACTER NODES");

    // engine_config.toml [Debug] draw-colliders: a wireframe of EVERY registered collider (the shapes the physics really tests).
    if (gDebugDrawColliders) drawColliderWireframes(VP, alpha, false);
    else if (gDebugShowHitboxes) drawColliderWireframes(VP, alpha, true);     // Settings > Show Hitboxes: only the shot volumes

    drawLines(VP, alpha, Vector3(ex, ey, ez));                // Line3D ribbons (beams, trails): after the opaque scene, still inside the scene pass
    drawParticles(VP, Vector3(ex, ey, ez));                    // billboard particles (hit leaves ...): one batched draw per material

    API_endDraw();
    if (!gDidGLDump) {
        dump3DState("07 - FINAL AFTER END_DRAW");
        gDidGLDump = true;
    }

    // ── Perf probe ────────────────────────────────────────────────────────────
    // CPU-side numbers only (GPU work is asynchronous and not counted here).
    // Published every 30 frames for the Debug panel; logged every 120.
    gPerfFrameMs += std::chrono::duration<float, std::milli>(
                        std::chrono::steady_clock::now() - perfT0).count();
    if (++gPerfFrames >= 30) {
        int animated = 0, nodes = 0;
        for (int i = 0; i < gNodeCount; i++) if (isVisible(gNodes[i])) { nodes++; if (animatorOf(gNodes[i])) animated++; }
        gStat3dCpuMs   = gPerfFrameMs / gPerfFrames;
        gStatSkinMs    = gPerfSkinMs  / gPerfFrames;
        gStatReskinned = (float)gPerfSkinned / gPerfFrames;
        gStatAnimated  = animated;
        gStatNodes     = nodes;
        // (the periodic [Perf] log line was removed — the Debug panel shows these live)
        gPerfFrames = 0; gPerfFrameMs = 0.f; gPerfSkinMs = 0.f; gPerfSkinned = 0;
    }
}

}  // namespace TDWorld

