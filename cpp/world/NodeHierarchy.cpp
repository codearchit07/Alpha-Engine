#include <cstring>
// =============================================================================
// world/NodeHierarchy.cpp  -  Parent / child: composing a node's LOCAL transform into world space (and its render-time equivalent)
// (split out of the old world/*.cpp; shared state: WorldInternal.h, public API: World.h)
// =============================================================================
#include "world/WorldInternal.h"
#include "animation/Animation3D.h"
#include "math/MatrixMath.h"

namespace TDWorld {

// =============================================================================
// Hierarchy: a node's transform is LOCAL to its parent (see Node3D::transform in nodes/Nodes.h)
// =============================================================================
static void localState(const Node3D* n, bool interpolated, float alpha, Vector3& p, Vector3& r) {
    if (interpolated) {
        if (const Collision3D* c = as<Collision3D>(const_cast<Node3D*>(n))) {   // bodied nodes draw from their interpolated state
            p = c->body.GetRenderPosition(alpha); r = c->body.GetRenderRotation(alpha);
            // A character's script turns it every rendered frame (PlayerMover.gs / Enemy.gs): its rotation is drawn as it is NOW. Blending the
            // last two physics steps' rotations would add up to 1/50 s of lag to every turn and spin a 180 degree turn the short way round.
            if (as<Character3D>(const_cast<Node3D*>(n))) r = n->transform.rotation;
            return;
        }
    }
    p = n->transform.position; r = n->transform.rotation;
}
// Bone by exact name, else by the part after the last ':' ("RightHand" finds "mixamorig:RightHand").
static int findBoneLoose(const Anim3D::Animator* an, const char* name) {
    if (!an || !an->skeleton) return -1;
    const int exact = an->skeleton->findBone(name);
    if (exact >= 0) return exact;
    const char* want = strrchr(name, ':'); want = want ? want + 1 : name;
    for (int i = 0; i < an->skeleton->boneCount; i++) {
        const char* have = strrchr(an->skeleton->bones[i].name, ':');
        have = have ? have + 1 : an->skeleton->bones[i].name;
        if (!strcmp(have, want)) return i;
    }
    return -1;
}
static void nodeWorldRec(const Node3D* n, bool interp, float alpha, Vector3& wp, Vector3& wr, int depth);

// The node's own Transform as a matrix (position, Euler rotation Y*X*Z, scale), relative to its parent (or to its bone).
static void localMatrix(const Node3D* n, bool interpolated, float alpha, float* LM) {
    const float D2R = 3.14159265f / 180.f;
    Vector3 lp, lr; localState(n, interpolated, alpha, lp, lr);
    float L[16], Ry[16], Rx[16], Rz[16], t1[16], t2[16], t3[16], Sl[16];
    matTranslate(L, lp.x, lp.y, lp.z);
    matRotateY(Ry, lr.y * D2R); matRotateX(Rx, lr.x * D2R); matRotateZ(Rz, lr.z * D2R);
    matMul(t1, L, Ry); matMul(t2, t1, Rx); matMul(t3, t2, Rz);
    matScale3(Sl, n->transform.scale.x, n->transform.scale.y, n->transform.scale.z);
    matMul(LM, t3, Sl);
}
static const Node3D* parentOf(const Node3D* n) { return (n && n->parentId >= 0) ? findNodeById(n->parentId) : nullptr; }

// True when the node sits on a bone itself or anywhere below a bone-attached node (a weapon model under the hand node).
bool onBone(const Node3D* n) {
    for (int d = 0; n && d < 16; d++, n = parentOf(n)) if (n->attachBone[0]) return true;
    return false;
}

// World matrix of a node attached to a BONE of its parent (attachTo + attachBone), column-major:
//     parentModel * boneWorld * local          parentModel = T(parent pos) * Ry(parent yaw) * S(parent scale)
// boneWorld is the bone in the parent MESH's space (the same space the skinned vertices are in); its basis is
// re-normalised so a scale baked into the rig's root (cm -> m) does not shrink the attached node. `local` is the node's
// own Transform (position / Euler rotation Y*X*Z / scale), now relative to the BONE: the weapon sits in the hand and
// turns with it. Returns false when the node is not bone-attached or the parent / bone cannot be found.
static bool boneAttachMatrix(const Node3D* n, bool interpolated, float alpha, float* M) {
    if (!n || !n->attachBone[0]) return false;
    Node3D* par = (n->parentId >= 0) ? findNodeById(n->parentId) : nullptr;
    if (!par && n->attachNode[0]) { par = findNode(n->attachNode); if (par) const_cast<Node3D*>(n)->parentId = par->id; }
    if (!par) return false;
    const Anim3D::Animator* an = animatorOf(par);
    const int bi = findBoneLoose(an, n->attachBone);
    if (bi < 0) return false;
    const float D2R = 3.14159265f / 180.f;
    Vector3 pp, pr; nodeWorldRec(par, interpolated, alpha, pp, pr, 1);
    float T[16], R[16], S[16], TR[16], PM[16];
    matTranslate(T, pp.x, pp.y, pp.z); matRotateY(R, pr.y * D2R); matScale3(S, par->transform.scale.x, par->transform.scale.y, par->transform.scale.z);
    matMul(TR, T, R); matMul(PM, TR, S);

    const float* b = an->boneWorld[bi].m;
    float B[16]; matIdentity(B);
    for (int c = 0; c < 3; c++) {
        float x = b[c*4], y = b[c*4+1], z = b[c*4+2], l = sqrtf(x*x + y*y + z*z);
        if (l < 1e-8f) { B[c*4+c] = 1.f; continue; }
        B[c*4] = x/l; B[c*4+1] = y/l; B[c*4+2] = z/l;
    }
    B[12] = b[12]; B[13] = b[13]; B[14] = b[14];

    float LM[16]; localMatrix(n, interpolated, alpha, LM);
    float PB[16]; matMul(PB, PM, B);
    matMul(M, PB, LM);
    return true;
}

// World matrix of a bone-attached node, or of a descendant of one: the descendants compose their local matrices on top of the
// bone-attached ancestor's matrix, so the hand node's scale / rotation reach the weapon model it holds.
bool nodeAttachMatrix(const Node3D* n, bool interpolated, float alpha, float* M) {
    if (!n) return false;
    if (n->attachBone[0]) return boneAttachMatrix(n, interpolated, alpha, M);
    float acc[16]; localMatrix(n, interpolated, alpha, acc);
    const Node3D* cur = parentOf(n);
    for (int d = 0; cur && d < 16; d++, cur = parentOf(cur)) {
        float t[16];
        if (cur->attachBone[0]) {
            float AM[16];
            if (!boneAttachMatrix(cur, interpolated, alpha, AM)) return false;
            matMul(t, AM, acc); memcpy(M, t, sizeof(t)); return true;
        }
        float lm[16]; localMatrix(cur, interpolated, alpha, lm);
        matMul(t, lm, acc); memcpy(acc, t, sizeof(t));
    }
    return false;
}

static void nodeWorldRec(const Node3D* n, bool interp, float alpha, Vector3& wp, Vector3& wr, int depth) {
    Vector3 lp, lr; localState(n, interp, alpha, lp, lr);
    Node3D* par = (n->parentId >= 0 && depth < 16) ? findNodeById(n->parentId) : nullptr;
    if (!par && n->attachNode[0] && depth < 16) {                  // attachTo="Player": link once that node exists
        par = findNode(n->attachNode);
        if (par) const_cast<Node3D*>(n)->parentId = par->id;
    }
    if (!par) { wp = lp; wr = lr; return; }
    Vector3 pp, pr; nodeWorldRec(par, interp, alpha, pp, pr, depth + 1);
    float yaw = n->inheritRotation ? pr.y * (3.14159265f / 180.f) : 0.f, c = cosf(yaw), sn = sinf(yaw);
    Vector3 off = lp;
    if (onBone(n)) {                                                // on a bone (or below one): the world position is the attach matrix's origin
        float AM[16];
        if (nodeAttachMatrix(n, interp, alpha, AM)) {
            wp = Vector3(AM[12], AM[13], AM[14]);
            wr = Vector3(pr.x + lr.x, pr.y + lr.y, pr.z + lr.z);
            return;
        }
    }
    wp = Vector3(pp.x + off.x * c - off.z * sn, pp.y + off.y, pp.z + off.x * sn + off.z * c);   // yaw turn: local forward (0,0,-1) -> (sin,0,-cos)
    wr = n->inheritRotation ? Vector3(pr.x + lr.x, pr.y + lr.y, pr.z + lr.z) : lr;
}
void nodeWorld(const Node3D* n, bool interpolated, float alpha, Vector3& pos, Vector3& rot) {
    if (!n) { pos = Vector3(0, 0, 0); rot = Vector3(0, 0, 0); return; }
    nodeWorldRec(n, interpolated, alpha, pos, rot, 0);
}
void setNodeParent(Node3D* child, Node3D* parent) {
    if (!child) return;
    if (!parent) { child->parentId = -1; return; }
    for (Node3D* a = parent; a; a = (a->parentId >= 0 ? findNodeById(a->parentId) : nullptr))   // a node cannot sit under itself
        if (a == child) { LOGE("setNodeParent: '%s' under '%s' would make a cycle", child->name, parent->name); return; }
    child->parentId = parent->id;
}
Vector3 renderWorldPos(Node3D* n, float alpha) { Vector3 p, r; nodeWorld(n, true, alpha, p, r); return p; }
Vector3 renderWorldRot(Node3D* n, float alpha) { Vector3 p, r; nodeWorld(n, true, alpha, p, r); return r; }
}  // namespace TDWorld

