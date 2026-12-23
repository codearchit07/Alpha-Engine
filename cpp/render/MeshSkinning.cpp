// =============================================================================
// render/MeshSkinning.cpp  -  Skinning (CPU + GPU), per-node animation state, bone packing, visibility
// (split out of the old render/*.cpp; shared state: RenderInternal.h, public API: RenderAPI.h)
// =============================================================================
#include "render/RenderInternal.h"


// =============================================================================
// Skinning update
// =============================================================================
void API_updateMeshSkinning(int idx, float dt) {
    if(idx<0||idx>=gMeshCount) return;
    Mesh& m=gMeshes[idx];
    if(!m.animator||!m.skeleton||!m.skinVerts||!m.skinnedOut||!m.dynVBO) return;
    Anim3D::updateAnim(m.animator, dt);
    Anim3D::applySkinning(m.animator, m.skinVerts, m.skinVertCount, m.skinnedOut);
    glBindBuffer(GL_ARRAY_BUFFER, m.dynVBO);
    glBufferSubData(GL_ARRAY_BUFFER, 0,
                    m.skinVertCount * 8 * (int)sizeof(float), m.skinnedOut);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

// =============================================================================
// Per-instance animation — see Node3D::animator comment in world/World.h.
// =============================================================================
void API_initNodeAnimation(Node3D* n) {
    if (!n) return;
    Mesh3D* ch = as<Mesh3D>(n);          // per-instance animation state lives on the Mesh3D
    if (!ch) return;
    int meshIdx = ch->meshIdx;
    if (meshIdx < 0 || meshIdx >= gMeshCount) return;
    if (ch->animator) return;   // already initialised — safe to call more than once

    Mesh& m = gMeshes[meshIdx];
    if (!m.animator || !m.skeleton || !m.skinVerts || m.skinVertCount <= 0)
        return;   // not a skinned mesh — node keeps using shared static geometry as-is

    // Raw-copy the mesh's template Animator: gives this node its own
    // curClip/curTime/boneWorld/skinMat, while the copied clips[] entries
    // still point at the SAME heap keyframe buffers as the template. That's
    // intentional and safe — those buffers are read-only during playback and
    // are only ever owned/freed at the Mesh level (freeAnimator() is never
    // called on a per-node animator anywhere in this codebase).
    Anim3D::Animator* an = MM_ALLOC_T(Anim3D::Animator, 1);
    if (!an) return;
    memcpy(an, m.animator, sizeof(Anim3D::Animator));
    ch->animator = an;
    if (gAnimNodeCount < 512) gAnimNodes[gAnimNodeCount++] = n;

    ch->skinnedOut = MM_ALLOC_T(float, m.skinVertCount * 8);
    if (!ch->skinnedOut) { MM_FREE(an); ch->animator = nullptr; return; }
    // The GPU buffer (dynVBO) is NOT created here: this runs on the simulation thread when a script Instantiates a node,
    // and GL objects belong to the GL thread. API_ensureNodeAnimationGL() creates it on the first frame that draws it.
}

// GL thread only. Gives a node that has its own animator (API_initNodeAnimation) its dynamic vertex buffer.
void API_ensureNodeAnimationGL(Node3D* n) {
    Mesh3D* ch = as<Mesh3D>(n);
    if (!ch || !ch->animator || !ch->skinnedOut || ch->dynVBO) return;
    const int meshIdx = ch->meshIdx;
    if (meshIdx < 0 || meshIdx >= gMeshCount) return;
    const Mesh& m = gMeshes[meshIdx];
    if (m.skinVertCount <= 0) return;
    unsigned int vbo = 0;
    glGenBuffers(1, &vbo);
    ch->dynVBO = vbo;
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 m.skinVertCount * 8 * (int)sizeof(float), nullptr, GL_DYNAMIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void API_updateNodeSkinning(Node3D* n, float dt, bool skinGeometry) {
    if (!n) return;
    Mesh3D* ch = as<Mesh3D>(n);
    if (!ch || !ch->animator || !ch->skinnedOut || !ch->dynVBO) return;
    int meshIdx = meshIndexOf(n);
    if (meshIdx < 0 || meshIdx >= gMeshCount) return;
    Mesh& m = gMeshes[meshIdx];
    if (!m.skinVerts) return;

    // Clock + bone matrices always advance (cheap), so the pose is correct the
    // moment the node becomes visible / is next re-skinned.
    Anim3D::updateAnim(ch->animator, dt);
    if (!skinGeometry) return;

    Anim3D::applySkinning(ch->animator, m.skinVerts, m.skinVertCount, ch->skinnedOut);
    // glBufferData (not SubData) with the full payload: re-specifies the store,
    // so the driver never has to stall on / copy a buffer the GPU is still
    // reading from the previous frame. Same size + usage as at creation.
    glBindBuffer(GL_ARRAY_BUFFER, ch->dynVBO);
    glBufferData(GL_ARRAY_BUFFER,
                 m.skinVertCount * 8 * (int)sizeof(float), ch->skinnedOut, GL_DYNAMIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

bool API_gpuSkinAvailable()            { return gGpuSkinAvail; }
bool API_gpuSkinActive()               { return gGpuSkinAvail && gGpuSkinEnabled; }
void API_setGpuSkinEnabled(bool on)    { gGpuSkinEnabled = on; }
bool API_gpuSkinEnabled()              { return gGpuSkinEnabled; }

// Static per-mesh vertex buffer for GPU skinning: bind pose + joints + weights.
// One per MESH (shared by every enemy using it) instead of one 640 KB dynamic
// buffer per character that had to be rebuilt every frame.
//
// The mesh is stored as an expanded triangle list (3 vertices per triangle, no
// sharing). Skinning that on the GPU would run the vertex shader 3x more often
// than needed, so identical vertices (same position/normal/uv/joints/weights)
// are merged here and drawn through a 16-bit index buffer. The index buffer
// keeps the ORIGINAL triangle order, so the existing part ranges
// (start/count) still address it directly.
bool RenderInternal::ensureSkinVBO(Mesh& m) {
    if (m.skinVBO) return true;
    if (!m.skinVerts || m.skinVertCount <= 0 || m.skinVertCount != m.vertCount) return false;
    const int n = m.skinVertCount;
    float* buf = (float*)malloc((size_t)n * 16 * sizeof(float));
    if (!buf) return false;
    for (int i = 0; i < n; i++) {
        const Anim3D::SkinVertex& sv = m.skinVerts[i];
        float* o = buf + (size_t)i * 16;
        o[0]=sv.x;  o[1]=sv.y;  o[2]=sv.z;
        o[3]=sv.nx; o[4]=sv.ny; o[5]=sv.nz;
        o[6]=sv.u;  o[7]=sv.v;
        for (int k = 0; k < 4; k++) {
            int   bi = sv.boneIdx[k];
            float w  = sv.weight[k];
            // Same rule as the CPU path: ignore invalid / ~zero weights.
            if (bi < 0 || bi >= Anim3D::MAX_BONES || w < 1e-5f) { bi = 0; w = 0.f; }
            o[8 + k]  = (float)bi;
            o[12 + k] = w;
        }
    }

    // ── merge identical vertices ────────────────────────────────────────────
    int tableCap = 1; while (tableCap < n * 2) tableCap <<= 1;
    std::vector<int>      table((size_t)tableCap, 0);        // 0 = empty, else uniqueIndex+1
    std::vector<float>    uniq; uniq.reserve((size_t)n * 16 / 2);
    std::vector<uint32_t> idx((size_t)n);
    int uniqueCount = 0;
    for (int i = 0; i < n; i++) {
        const float* v = buf + (size_t)i * 16;
        uint64_t h = 1469598103934665603ULL;                 // FNV-1a over the 64 bytes
        const unsigned char* bp = (const unsigned char*)v;
        for (int b = 0; b < 64; b++) { h ^= bp[b]; h *= 1099511628211ULL; }
        uint32_t slot = (uint32_t)(h & (uint64_t)(tableCap - 1));
        for (;;) {
            int t = table[slot];
            if (t == 0) {
                table[slot] = ++uniqueCount;
                uniq.insert(uniq.end(), v, v + 16);
                idx[i] = (uint32_t)(uniqueCount - 1);
                break;
            }
            if (memcmp(&uniq[(size_t)(t - 1) * 16], v, 64) == 0) { idx[i] = (uint32_t)(t - 1); break; }
            slot = (slot + 1) & (uint32_t)(tableCap - 1);
        }
    }

    const bool indexed = (uniqueCount <= 65535);
    glGenBuffers(1, &m.skinVBO);
    glBindBuffer(GL_ARRAY_BUFFER, m.skinVBO);
    if (indexed) {
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)uniqueCount * SKIN_STRIDE_BYTES, uniq.data(), GL_STATIC_DRAW);
        std::vector<uint16_t> idx16((size_t)n);
        for (int i = 0; i < n; i++) idx16[i] = (uint16_t)idx[i];
        glGenBuffers(1, &m.skinIBO);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.skinIBO);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)n * sizeof(uint16_t), idx16.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    } else {
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)n * SKIN_STRIDE_BYTES, buf, GL_STATIC_DRAW);   // too many uniques: plain list
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    free(buf);
    return true;
}

static bool gBindPoseView = false;
void API_setBindPoseView(bool on) { gBindPoseView = on; }
bool API_bindPoseView()           { return gBindPoseView; }

const float* API_packNodeBones(const Node3D* n, int* outVecs) {
    static float buf[Anim3D::MAX_BONES * 12];
    if (outVecs) *outVecs = 0;
    if (!n) return nullptr;
    Anim3D::Animator* nAnim = animatorOf(const_cast<Node3D*>(n));
    if (!nAnim || !nAnim->skeleton) return nullptr;
    int bc = nAnim->skeleton->boneCount;
    if (bc > Anim3D::MAX_BONES) bc = Anim3D::MAX_BONES;
    for (int b = 0; b < bc; b++) {
        float* o = buf + b * 12;                       // 3 rows of a 3x4 affine matrix
        // T-pose view uses the rest-pose skin matrices (NOT identity: for a rig
        // whose armature has a scale, rest-chain * inverse-bind is e.g. 100*I).
        const float* m = (gBindPoseView ? nAnim->bindSkin[b].m : nAnim->skinMat[b].m);   // column-major
        o[0]=m[0]; o[1]=m[4]; o[2]=m[8];  o[3]=m[12];
        o[4]=m[1]; o[5]=m[5]; o[6]=m[9];  o[7]=m[13];
        o[8]=m[2]; o[9]=m[6]; o[10]=m[10];o[11]=m[14];
    }
    if (outVecs) *outVecs = bc * 3;
    return buf;
}

bool API_isNodeVisible(int meshIdx, float posX, float posY, float posZ,
                       float scaleX, float scaleY, float scaleZ,
                       const FrustumPlane* frustum)
{
    if (meshIdx < 0 || meshIdx >= gMeshCount) return false;
    const Mesh* m = &gMeshes[meshIdx];
    // Identical maths to API_drawNode()'s cull — keep the two in sync.
    float cx=(m->aabbMin.x+m->aabbMax.x)*0.5f*scaleX+posX;
    float cy=(m->aabbMin.y+m->aabbMax.y)*0.5f*scaleY+posY;
    float cz=(m->aabbMin.z+m->aabbMax.z)*0.5f*scaleZ+posZ;
    float ex=(m->aabbMax.x-m->aabbMin.x)*scaleX;
    float ey=(m->aabbMax.y-m->aabbMin.y)*scaleY;
    float ez=(m->aabbMax.z-m->aabbMin.z)*scaleZ;
    float cullR=sqrtf(ex*ex+ey*ey+ez*ez)*0.5f+0.2f;
    return API_sphereInFrustum(frustum,cx,cy,cz,cullR);
}

GLuint API_getNodeDrawVBO(const Node3D* n) {
    if (!n) return 0;
    if (dynVBOOf(n)) return dynVBOOf(n);   // per-instance skinned buffer
    int meshIdx = meshIndexOf(const_cast<Node3D*>(n));
    if (meshIdx < 0 || meshIdx >= gMeshCount) return 0;
    const Mesh& m = gMeshes[meshIdx];
    return (m.dynVBO && m.skinVerts) ? m.dynVBO : m.vbo;   // shared fallback, unchanged
}

