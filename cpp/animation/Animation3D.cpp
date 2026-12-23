#include "animation/Animation3D.h"
#include "foundation/MemoryManager.h"
#include "io/FileSystem.h"
#include <android/log.h>
#include <android/asset_manager.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <vector>
#include <stdio.h>

#undef  TAG
#define TAG "Anim3D"
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)
#define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

namespace Anim3D {

// =============================================================================
// Math
// =============================================================================

Vec3 vec3Add  (Vec3 a, Vec3 b)         { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
Vec3 vec3Scale(Vec3 a, float s)         { return {a.x*s,   a.y*s,   a.z*s  }; }
Vec3 vec3Lerp (Vec3 a, Vec3 b, float t) {
    return {a.x+(b.x-a.x)*t, a.y+(b.y-a.y)*t, a.z+(b.z-a.z)*t};
}
static float vec3Dot  (Vec3 a, Vec3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
static float vec3Len(Vec3 v) { return sqrtf(vec3Dot(v,v)); }
static Vec3  vec3Norm(Vec3 v) {
    float l = vec3Len(v); return (l>1e-8f) ? vec3Scale(v,1.f/l) : Vec3{0,1,0};
}

Quat quatConj(Quat q) { return { -q.x, -q.y, -q.z, q.w }; }

Quat quatMul(Quat a, Quat b) {
    return {
        a.w*b.x + a.x*b.w + a.y*b.z - a.z*b.y,
        a.w*b.y - a.x*b.z + a.y*b.w + a.z*b.x,
        a.w*b.z + a.x*b.y - a.y*b.x + a.z*b.w,
        a.w*b.w - a.x*b.x - a.y*b.y - a.z*b.z
    };
}

Quat quatNlerp(Quat a, Quat b, float t) {
    // Ensure shortest path
    float dot = a.x*b.x + a.y*b.y + a.z*b.z + a.w*b.w;
    if (dot < 0.f) { b.x=-b.x; b.y=-b.y; b.z=-b.z; b.w=-b.w; }
    Quat q = {
        a.x + (b.x-a.x)*t,
        a.y + (b.y-a.y)*t,
        a.z + (b.z-a.z)*t,
        a.w + (b.w-a.w)*t
    };
    float len = sqrtf(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w);
    if (len < 1e-8f) return {0,0,0,1};
    float inv = 1.f/len;
    return {q.x*inv, q.y*inv, q.z*inv, q.w*inv};
}

// Euler (degrees, XYZ order) → quaternion
Quat quatFromEulerDeg(float rx, float ry, float rz) {
    float hx = rx * (3.14159265f/180.f) * 0.5f;
    float hy = ry * (3.14159265f/180.f) * 0.5f;
    float hz = rz * (3.14159265f/180.f) * 0.5f;
    float cx = cosf(hx), sx = sinf(hx);
    float cy = cosf(hy), sy = sinf(hy);
    float cz = cosf(hz), sz = sinf(hz);
    // XYZ extrinsic = ZYX intrinsic
    return {
        sx*cy*cz + cx*sy*sz,
        cx*sy*cz - sx*cy*sz,
        cx*cy*sz + sx*sy*cz,
        cx*cy*cz - sx*sy*sz
    };
}

void mat4Identity(Mat4* m) {
    memset(m->m, 0, sizeof(m->m));
    m->m[0]=m->m[5]=m->m[10]=m->m[15]=1.f;
}

// Column-major matrix multiply: out = a * b
void mat4Mul(Mat4* out, const Mat4* a, const Mat4* b) {
    Mat4 tmp;
    for (int col = 0; col < 4; col++) {
        for (int row = 0; row < 4; row++) {
            float sum = 0.f;
            for (int k = 0; k < 4; k++)
                sum += a->m[k*4+row] * b->m[col*4+k];
            tmp.m[col*4+row] = sum;
        }
    }
    *out = tmp;
}

// Build column-major TRS matrix from scale, rotation (quat), translation
void mat4FromSRT(Mat4* out, Vec3 s, Quat r, Vec3 t) {
    // Rotation part from quaternion
    float xx=r.x*r.x, yy=r.y*r.y, zz=r.z*r.z;
    float xy=r.x*r.y, xz=r.x*r.z, yz=r.y*r.z;
    float wx=r.w*r.x, wy=r.w*r.y, wz=r.w*r.z;
    // Column 0
    out->m[0]  = (1.f-2.f*(yy+zz))*s.x;
    out->m[1]  = (2.f*(xy+wz))     *s.x;
    out->m[2]  = (2.f*(xz-wy))     *s.x;
    out->m[3]  = 0.f;
    // Column 1
    out->m[4]  = (2.f*(xy-wz))     *s.y;
    out->m[5]  = (1.f-2.f*(xx+zz)) *s.y;
    out->m[6]  = (2.f*(yz+wx))     *s.y;
    out->m[7]  = 0.f;
    // Column 2
    out->m[8]  = (2.f*(xz+wy))     *s.z;
    out->m[9]  = (2.f*(yz-wx))     *s.z;
    out->m[10] = (1.f-2.f*(xx+yy)) *s.z;
    out->m[11] = 0.f;
    // Column 3 — translation
    out->m[12] = t.x;
    out->m[13] = t.y;
    out->m[14] = t.z;
    out->m[15] = 1.f;
}


Vec3 mat4TransformNormal(const Mat4* m, Vec3 n) {
    // Upper 3×3 only (no translation)
    Vec3 r = {
        m->m[0]*n.x + m->m[4]*n.y + m->m[8] *n.z,
        m->m[1]*n.x + m->m[5]*n.y + m->m[9] *n.z,
        m->m[2]*n.x + m->m[6]*n.y + m->m[10]*n.z
    };
    return vec3Norm(r);
}

// Invert a rigid-body (SRT) matrix — far cheaper than full 4×4 inverse
static void mat4InvertRigid(Mat4* out, const Mat4* m) {
    // R^T (transpose of rotation submatrix) gives inverse rotation
    // t_inv = -R^T * t
    mat4Identity(out);
    // Transpose upper-left 3×3
    out->m[0]=m->m[0]; out->m[4]=m->m[1]; out->m[8] =m->m[2];
    out->m[1]=m->m[4]; out->m[5]=m->m[5]; out->m[9] =m->m[6];
    out->m[2]=m->m[8]; out->m[6]=m->m[9]; out->m[10]=m->m[10];
    // Inverse translation
    out->m[12] = -(out->m[0]*m->m[12] + out->m[4]*m->m[13] + out->m[8] *m->m[14]);
    out->m[13] = -(out->m[1]*m->m[12] + out->m[5]*m->m[13] + out->m[9] *m->m[14]);
    out->m[14] = -(out->m[2]*m->m[12] + out->m[6]*m->m[13] + out->m[10]*m->m[14]);
}

// =============================================================================
// Skeleton helpers
// =============================================================================

int Skeleton::findBone(const char* name) const {
    for (int i = 0; i < boneCount; i++)
        if (!strcmp(bones[i].name, name)) return i;
    return -1;
}

// =============================================================================
// .anim file parser  (shared by loadSkeleton + loadClip)
//
// Grammar (line-oriented):
//   skeleton { bone { name:X parent:N rest: tx ty tz  rx ry rz  sx sy sz } }
//   clip { name:X loop:true fps:30 frames:N
//          frame { bone:X srt: tx ty tz  rx ry rz  sx sy sz } }
// =============================================================================

static void trimStr(char* s) {
    int n = (int)strlen(s);
    while (n > 0 && (s[n-1]==' '||s[n-1]=='\t'||s[n-1]=='\r'||s[n-1]=='\n')) s[--n]=0;
    int st = 0;
    while (s[st]==' '||s[st]=='\t') st++;
    if (st) memmove(s, s+st, strlen(s+st)+1);
}

static void parseKeyVal(const char* line, char* key, char* val) {
    key[0] = val[0] = 0;
    const char* colon = strchr(line, ':');
    if (!colon) return;
    int kl = (int)(colon - line);
    if (kl <= 0 || kl >= 63) return;
    strncpy(key, line, kl); key[kl]=0; trimStr(key);
    strncpy(val, colon+1, 255); val[255]=0; trimStr(val);
}

// =============================================================================
// loadSkeleton — parse .anim asset, build Skeleton + Animator
// =============================================================================

Skeleton* loadSkeleton(AAssetManager* mgr, const char* animFile,
                       Animator* out_animator)
{
    if (!mgr || !animFile || !out_animator) return nullptr;

    AAsset* a = FileSystem::openAsset(animFile);
    if (!a) { LOGE("Anim asset missing: '%s'", animFile); return nullptr; }

    int sz = (int)AAsset_getLength(a);
    std::vector<char> animBuf(sz + 1);
    AAsset_read(a, animBuf.data(), sz);
    AAsset_close(a); a = nullptr;
    animBuf[sz] = '\0';
    const char* d = animBuf.data();
    LOGI("loadSkeleton '%s' (%d bytes)", animFile, sz);

    Skeleton* sk = MM_ALLOC_T(Skeleton, 1);
    memset(sk, 0, sizeof(Skeleton));

    initAnimator(out_animator, sk);

    // ── State machine parser ──────────────────────────────────────────────────
    enum Section { SEC_NONE, SEC_SKELETON, SEC_BONE, SEC_CLIP, SEC_FRAME } sec = SEC_NONE;
    int  depth     = 0;          // brace depth
    int  curBone   = -1;         // bone being parsed inside skeleton{}
    int  curClipI  = -1;         // clip index being built inside clip{}
    int  frameIdx  = 0;          // current frame within clip
    int  frameBone = -1;         // bone index for current frame{} block
    bool inClip    = false;      // inside a clip{} block
    char clipName[64]  = {};
    float clipFps = 30.f;
    int   clipFrames = 0;
    bool  clipLoop = true;

    char line[512];
    int off = 0;
    while (off < sz) {
        int l = 0;
        while (off < sz && d[off] != '\n' && l < 511) line[l++] = d[off++];
        line[l] = 0; if (off < sz) off++;
        trimStr(line);
        if (!line[0] || line[0] == '#') continue;

        // Count braces
        for (int ci = 0; line[ci]; ci++) {
            if (line[ci] == '{') depth++;
            if (line[ci] == '}') depth--;
        }

        // Detect section keywords
        if (strstr(line, "skeleton") && strstr(line, "{")) { sec = SEC_SKELETON; continue; }
        if (strstr(line, "bone")     && strstr(line, "{") && sec == SEC_SKELETON) {
            sec = SEC_BONE;
            curBone = sk->boneCount++;
            Bone* b = &sk->bones[curBone];
            memset(b, 0, sizeof(Bone));
            b->parentIdx = -1;
            b->restS = {1,1,1};
            continue;
        }
        if (strstr(line, "clip")  && strstr(line, "{")) {
            sec = SEC_CLIP; inClip = true;
            curClipI = out_animator->clipCount;
            if (curClipI < MAX_CLIPS) {
                out_animator->clipCount++;
                AnimClip* cl = &out_animator->clips[curClipI];
                memset(cl, 0, sizeof(AnimClip));
                cl->fps = 30.f; cl->loop = true;
            }
            frameIdx = 0;
            continue;
        }
        if (strstr(line, "frame") && strstr(line, "{") && inClip) {
            sec = SEC_FRAME; frameBone = -1;
            // Allocate keys on first frame block (boneCount + frameCount now known)
            if (curClipI >= 0 && curClipI < MAX_CLIPS) {
                AnimClip* cl = &out_animator->clips[curClipI];
                if (!cl->keys && cl->frameCount > 0) {
                    cl->boneCount = sk->boneCount;
                    if (!cl->allocKeys())
                        LOGE("loadSkeleton: allocKeys failed for clip %d", curClipI);
                }
            }
            continue;
        }

        // Closing brace — pop section
        if (strstr(line, "}")) {
            if      (sec == SEC_FRAME)    { sec = SEC_CLIP; frameBone = -1; frameIdx++; }
            else if (sec == SEC_BONE)     { sec = SEC_SKELETON; }
            else if (sec == SEC_CLIP)     { sec = SEC_NONE; inClip = false; }
            else if (sec == SEC_SKELETON) { sec = SEC_NONE; }
            continue;
        }

        // Key:value parsing
        char key[64]={}, val[256]={};
        parseKeyVal(line, key, val);
        if (!key[0]) continue;

        // ── Bone fields ───────────────────────────────────────────────────────
        if (sec == SEC_BONE && curBone >= 0) {
            Bone* b = &sk->bones[curBone];
            if (!strcmp(key,"name"))   { strncpy(b->name, val, 63); }
            else if (!strcmp(key,"parent")) {
                // Parent can be index or name
                int pi = atoi(val);
                if (pi >= 0) b->parentIdx = pi;
                else         b->parentIdx = sk->findBone(val);
            }
            else if (!strcmp(key,"rest")) {
                float tx,ty,tz,rx,ry,rz,sx,sy,sz;
                if (sscanf(val,"%f %f %f %f %f %f %f %f %f",
                           &tx,&ty,&tz,&rx,&ry,&rz,&sx,&sy,&sz) == 9) {
                    b->restT = {tx,ty,tz};
                    b->restR = quatFromEulerDeg(rx,ry,rz);
                    b->restS = {sx,sy,sz};
                }
            }
        }
        // ── Clip header fields ────────────────────────────────────────────────
        else if (sec == SEC_CLIP && curClipI >= 0 && curClipI < MAX_CLIPS) {
            AnimClip* cl = &out_animator->clips[curClipI];
            if      (!strcmp(key,"name"))   { strncpy(cl->name, val, 63); }
            else if (!strcmp(key,"fps"))    { cl->fps = (float)atof(val); }
            else if (!strcmp(key,"frames")) { cl->frameCount = atoi(val); }
            else if (!strcmp(key,"loop"))   { cl->loop = (!strcmp(val,"true")||!strcmp(val,"1")); }
        }
        // ── Frame fields ──────────────────────────────────────────────────────
        else if (sec == SEC_FRAME && curClipI >= 0 && curClipI < MAX_CLIPS) {
            AnimClip* cl = &out_animator->clips[curClipI];
            if (!strcmp(key,"bone")) {
                frameBone = sk->findBone(val);
                if (frameBone < 0) LOGE("Frame: unknown bone '%s'", val);
            }
            else if (!strcmp(key,"srt") && frameBone >= 0) {
                if (frameIdx < MAX_KEYFRAMES) {
                    float tx,ty,tz,rx,ry,rz,sx,sy,sz;
                    if (sscanf(val,"%f %f %f %f %f %f %f %f %f",
                               &tx,&ty,&tz,&rx,&ry,&rz,&sx,&sy,&sz) == 9) {
                        if (cl->keys) {
                            Keyframe& kf = cl->kf(frameBone, frameIdx);
                            kf.t = {tx,ty,tz};
                            kf.r = quatFromEulerDeg(rx,ry,rz);
                            kf.s = {sx,sy,sz};
                        }
                    }
                }
            }
        }
    }

    AAsset_close(a);

    // ── Compute inverse bind-pose matrices ────────────────────────────────────
    // Forward pass: world-space bind matrices for each bone
    //
    // BUG FIX: boneWorld was an uninitialized local array, and the loop
    // below silently assumed every bone's parentIdx is LESS than its own
    // index (i.e. the bones[] array is in topological order — parents
    // always listed before their children). That ordering is never
    // actually verified; it depends entirely on whatever tool exported
    // this asset's parent indices. If even one bone in this specific rig
    // violates it, boneWorld[b->parentIdx] reads UNINITIALIZED STACK
    // MEMORY — garbage that differs by device/compiler/binary layout, and
    // gets baked permanently into that bone's invBind matrix for the
    // entire session. That reproduces exactly the reported symptom: mesh
    // fragments rendering at wildly wrong, but per-session CONSISTENT,
    // positions — and being device-dependent, since stack garbage differs
    // per device. Zero-initializing below removes the uninitialized-read
    // risk entirely, and the parentIdx guard logs loudly if this rig
    // really does have non-topological ordering, instead of silently
    // reading whatever happens to be there.
    Mat4 boneWorld[MAX_BONES];
    for (int i = 0; i < MAX_BONES; i++) mat4Identity(&boneWorld[i]);

    for (int i = 0; i < sk->boneCount; i++) {
        Bone* b = &sk->bones[i];
        Mat4 local;
        mat4FromSRT(&local, b->restS, b->restR, b->restT);
        if (b->parentIdx < 0) {
            boneWorld[i] = local;
        } else if (b->parentIdx >= i || b->parentIdx >= MAX_BONES) {
            // Non-topological (or corrupt) parent index — the parent
            // hasn't been computed yet (or doesn't exist at all). Rather
            // than silently read whatever is in boneWorld[parentIdx] (now
            // at least identity thanks to the zero-init above, but still
            // WRONG relative to this bone's real parent), treat as
            // unparented and say so loudly — this asset needs re-exporting
            // with bones in parent-before-child order.
            LOGE("Skeleton '%s': bone %d ('%s') has non-topological parentIdx=%d "
                 "(must be < %d) — treating as root. Re-export this rig with "
                 "bones ordered parent-before-child.",
                 animFile, i, b->name, b->parentIdx, i);
            boneWorld[i] = local;
        } else {
            mat4Mul(&boneWorld[i], &boneWorld[b->parentIdx], &local);
        }
        mat4InvertRigid(&b->invBind, &boneWorld[i]);
    }

    LOGI("Skeleton '%s': %d bones, %d clips",
         animFile, sk->boneCount, out_animator->clipCount);

    out_animator->skeleton = sk;
    return sk;
}

void freeSkeleton(Skeleton* sk) { MM_FREE(sk); }

void freeAnimator(Animator* an) {
    if (!an) return;
    for (int i = 0; i < an->clipCount; i++)
        an->clips[i].freeKeys();
}

// =============================================================================
// Animator
// =============================================================================

void computeBindPose(Animator* an) {
    if (!an || !an->skeleton) return;
    Skeleton* sk = an->skeleton;
    for (int i = 0; i < sk->boneCount && i < MAX_BONES; i++) {
        Bone* b = &sk->bones[i];
        Mat4 local;
        mat4FromSRT(&local, b->restS, b->restR, b->restT);
        if (b->parentIdx < 0) {
            mat4Mul(&an->boneWorld[i], &sk->rootAncTransform, &local);
        } else if (b->parentIdx >= i) {
            an->boneWorld[i] = local;
        } else {
            mat4Mul(&an->boneWorld[i], &an->boneWorld[b->parentIdx], &local);
        }
        mat4Mul(&an->skinMat[i], &an->boneWorld[i], &b->invBind);
        an->bindSkin[i] = an->skinMat[i];
    }
    an->poseValid = false; an->fadeActive = false;
}

void initAnimator(Animator* an, Skeleton* sk) {

    // Do NOT memset the whole Animator — clips[32] each have a keys pointer
    // that must stay null until allocKeys() is called per clip.
    // Field-by-field init is safe and fast.
    an->skeleton      = sk;
    an->clipCount     = 0;
    an->rigId         = -1;
    an->stateName[0]  = 0;
    an->poseValid     = false;
    an->fadeActive    = false;
    for (int L = 0; L < MAX_ANIM_LAYERS; L++) {
        AnimLayer& ly = an->layers[L];
        ly.name[0] = '\0'; ly.configured = false; ly.additive = false;
        for (int b = 0; b < MAX_BONES; b++) ly.included[b] = false;
        ly.clipIdx = -1; ly.curTime = 0.f; ly.playing = false;
        ly.weight = 0.f; ly.targetWeight = 0.f; ly.weightFading = false; ly.weightTime = 0.f; ly.weightDuration = 0.12f;
        ly.fadeActive = false; ly.fadeTime = 0.f; ly.fadeDuration = 0.1f; ly.poseValid = false;
    }
    an->curClip       = -1;
    an->curTime       = 0.f;
    an->playing       = false;
    an->playbackSpeed = 1.f;
    an->fadeClip      = -1;
    an->fadeTime      = 0.f;
    an->fadeDuration  = 0.f;
    // Null out all clip keys pointers
    for (int i = 0; i < MAX_CLIPS; i++) {
        memset(&an->clips[i], 0, sizeof(AnimClip));
        an->clips[i].keys = nullptr;
    }
    // Initialise all bone mats to identity
    for (int i = 0; i < MAX_BONES; i++) {
        mat4Identity(&an->boneWorld[i]);
        mat4Identity(&an->skinMat[i]);
        mat4Identity(&an->bindSkin[i]);
    }
}

void loadClip(Animator* an, AAssetManager* mgr, const char* animFile) {
    // Append additional clips from another .anim file (only parses clip{} blocks)
    if (!mgr || !an || !animFile) return;
    AAsset* a = FileSystem::openAsset(animFile);
    if (!a) { LOGE("loadClip: missing '%s'", animFile); return; }
    int sz = (int)AAsset_getLength(a);
    std::vector<char> clipBuf(sz + 1);
    AAsset_read(a, clipBuf.data(), sz);
    AAsset_close(a); a = nullptr;
    clipBuf[sz] = '\0';
    const char* d = clipBuf.data();

    // Reuse the same parser — just skip skeleton blocks
    bool inClip = false;
    bool inFrame = false;
    int  curClipI = -1;
    int  frameIdx = 0;
    int  frameBone = -1;

    char line[512];
    int off = 0;
    while (off < sz) {
        int l = 0;
        while (off < sz && d[off] != '\n' && l < 511) line[l++] = d[off++];
        line[l] = 0; if (off < sz) off++;
        trimStr(line);
        if (!line[0] || line[0] == '#') continue;

        if (strstr(line,"skeleton")&&strstr(line,"{")) { inClip=false; continue; }
        if (strstr(line,"clip")&&strstr(line,"{")) {
            inClip = true;
            curClipI = an->clipCount;
            if (curClipI < MAX_CLIPS) {
                an->clipCount++;
                AnimClip* cl = &an->clips[curClipI];
                memset(cl, 0, sizeof(AnimClip));
                cl->fps = 30.f; cl->loop = true;
            }
            frameIdx = 0; continue;
        }
        if (strstr(line,"frame")&&strstr(line,"{")&&inClip) {
            inFrame=true; frameBone=-1;
            if (curClipI >= 0 && curClipI < MAX_CLIPS) {
                AnimClip* cl = &an->clips[curClipI];
                if (!cl->keys && cl->frameCount > 0 && an->skeleton) {
                    cl->boneCount = an->skeleton->boneCount;
                    if (!cl->allocKeys())
                        LOGE("loadClip: allocKeys failed for clip %d", curClipI);
                }
            }
            continue;
        }
        if (strstr(line,"}")) {
            if (inFrame)       { inFrame=false; frameIdx++; }
            else if (inClip)   { inClip=false; }
            continue;
        }
        char key[64]={}, val[256]={};
        parseKeyVal(line, key, val);
        if (!key[0]) continue;

        if (inClip && !inFrame && curClipI >= 0 && curClipI < MAX_CLIPS) {
            AnimClip* cl = &an->clips[curClipI];
            if      (!strcmp(key,"name"))   strncpy(cl->name, val, 63);
            else if (!strcmp(key,"fps"))    cl->fps = (float)atof(val);
            else if (!strcmp(key,"frames")) cl->frameCount = atoi(val);
            else if (!strcmp(key,"loop"))   cl->loop = (!strcmp(val,"true")||!strcmp(val,"1"));
        }
        if (inFrame && curClipI >= 0 && curClipI < MAX_CLIPS) {
            AnimClip* cl = &an->clips[curClipI];
            if (!strcmp(key,"bone")) {
                frameBone = an->skeleton ? an->skeleton->findBone(val) : -1;
            } else if (!strcmp(key,"srt") && frameBone >= 0 && frameIdx < MAX_KEYFRAMES) {
                float tx,ty,tz,rx,ry,rz,sx,sy,sz;
                if (sscanf(val,"%f %f %f %f %f %f %f %f %f",
                           &tx,&ty,&tz,&rx,&ry,&rz,&sx,&sy,&sz) == 9) {
                    if (cl->keys) {
                        Keyframe& kf = cl->kf(frameBone, frameIdx);
                        kf.t={tx,ty,tz}; kf.r=quatFromEulerDeg(rx,ry,rz); kf.s={sx,sy,sz};
                    }
                }
            }
        }
    }
    AAsset_close(a);
    LOGI("loadClip '%s': now %d clips", animFile, an->clipCount);
}

int findClip(const Animator* an, const char* name) {
    for (int i = 0; i < an->clipCount; i++)
        if (!strcmp(an->clips[i].name, name)) return i;
    return -1;
}

void play(Animator* an, const char* clipName, bool forceRestart) {
    int idx = findClip(an, clipName);
    if (idx < 0) { LOGE("play: clip '%s' not found", clipName); return; }
    if (an->curClip == idx && !forceRestart) { an->playing = true; return; }
    an->curClip  = idx;
    an->curTime  = 0.f;
    an->fadeClip = -1;
    an->fadeActive = false;
    an->playing  = true;
}

// A bone is in the mask if its own name matches, or ANY ancestor's does
// ("upper body" usually lists one bone, e.g. "Spine1", and everything below
// it — arms, head, the gun — comes along).
static bool boneUnderMask(const Skeleton* sk, int boneIdx, const char** mask, int maskCount) {
    for (int b = boneIdx; b >= 0; b = sk->bones[b].parentIdx) {
        for (int m = 0; m < maskCount; m++) if (!strcmp(sk->bones[b].name, mask[m])) return true;
        if (sk->bones[b].parentIdx >= boneIdx) break;   // guard non-topological rigs (see the bind-pose note)
    }
    return false;
}

void configureLayer(Animator* an, int layerIdx, const char* name,
                    const char** mask, int maskCount, bool additive) {
    if (!an || !an->skeleton || layerIdx < 0 || layerIdx >= MAX_ANIM_LAYERS) return;
    AnimLayer& ly = an->layers[layerIdx];
    strncpy(ly.name, name, 23); ly.name[23] = '\0';
    ly.additive = additive;
    for (int b = 0; b < an->skeleton->boneCount; b++)
        ly.included[b] = boneUnderMask(an->skeleton, b, mask, maskCount);
    ly.configured = true;
}

int findLayer(Animator* an, const char* name) {
    if (!an) return -1;
    for (int L = 0; L < MAX_ANIM_LAYERS; L++) if (an->layers[L].configured && !strcmp(an->layers[L].name, name)) return L;
    return -1;
}

void playLayer(Animator* an, int layerIdx, const char* clipName, float fade, float weight, float weightFade) {
    if (!an || layerIdx < 0 || layerIdx >= MAX_ANIM_LAYERS || !an->layers[layerIdx].configured) return;
    int idx = findClip(an, clipName);
    if (idx < 0) { LOGE("playLayer: clip '%s' not found", clipName); return; }
    AnimLayer& ly = an->layers[layerIdx];
    // Restart from frame 0 for a genuinely new clip, OR when the SAME clip
    // has already finished playing (see the matching fix + comment on
    // crossFade() below for why checking only clipIdx isn't enough — a
    // one-shot overlay like "Shoot" retriggered while ly.playing is already
    // false would otherwise sit frozen on its last frame forever, since
    // ly.clipIdx never changed and curTime was never reset back to 0).
    if (ly.clipIdx != idx || !ly.playing) {
        if (fade > 0.f && ly.poseValid) {
            for (int i = 0; i < an->skeleton->boneCount && i < MAX_BONES; i++) {
                ly.fromT[i] = ly.poseT[i]; ly.fromS[i] = ly.poseS[i]; ly.fromR[i] = ly.poseR[i];
            }
            ly.fadeActive = true; ly.fadeTime = 0.f; ly.fadeDuration = fade;
        } else ly.fadeActive = false;
        ly.clipIdx = idx; ly.curTime = 0.f;
    }
    ly.playing = true;
    setLayerWeight(an, layerIdx, weight, weightFade);
}

void setLayerWeight(Animator* an, int layerIdx, float weight, float fadeTime) {
    if (!an || layerIdx < 0 || layerIdx >= MAX_ANIM_LAYERS) return;
    AnimLayer& ly = an->layers[layerIdx];
    float w = weight < 0.f ? 0.f : (weight > 1.f ? 1.f : weight);
    // Calling this every frame with the SAME target (e.g. "hold fire" re-asserting
    // weight=1 each tick) must not keep restarting the ease — it would then never
    // finish reaching the target. Only a genuinely new target restarts the fade.
    if (fabsf(w - ly.targetWeight) < 1e-4f && (ly.weightFading || fabsf(ly.weight - w) < 1e-4f)) return;
    ly.targetWeight = w;
    if (fadeTime <= 0.f) { ly.weight = ly.targetWeight; ly.weightFading = false; }
    else { ly.weightFading = true; ly.weightTime = 0.f; ly.weightDuration = fadeTime; }
}

void stopLayer(Animator* an, int layerIdx, float fadeTime) { setLayerWeight(an, layerIdx, 0.f, fadeTime); }

void crossFade(Animator* an, const char* clipName, float duration) {
    int idx = findClip(an, clipName);
    if (idx < 0) { LOGE("crossFade: clip '%s' not found", clipName); return; }
    // Only skip if we're genuinely still mid-playback of this same clip.
    // BUG FIX: this used to be just "an->curClip == idx" — but a one-shot
    // clip (loop=false, e.g. "Shoot") that has already finished sets
    // an->playing=false and freezes on its last frame; re-requesting that
    // exact same clip (firing again) hit this early-return and did nothing,
    // because curClip hadn't changed. The animation could then never play
    // again until something ELSE was requested first, which visibly looked
    // like "the animation is stuck / won't restart until it finishes" —
    // when actually it HAD finished, it just never got told to restart.
    // Checking an->playing too means "same clip, but it already ended" is
    // treated as a fresh start rather than a no-op.
    if (an->curClip == idx && an->playing) return;

    // Blend rules from animation.json ("blending" / "withAnimation" / "blendTime"):
    // smooth only when BOTH clips allow blending with each other, else a hard cut.
    float fade = duration;
    if (an->curClip >= 0 && an->curClip < an->clipCount) {
        const AnimClip& from = an->clips[an->curClip];
        const AnimClip& to   = an->clips[idx];
        if (!from.blendsWith(to.name) || !to.blendsWith(from.name)) fade = 0.f;
        else if (to.blendTime > 0.f)                                fade = to.blendTime;
    }

    // Snapshot the pose that is on screen RIGHT NOW (possibly itself mid-blend) and
    // fade from that: no pop at the start of the transition and no pop when a
    // transition is interrupted by another one.
    if (fade > 0.f && an->poseValid && an->skeleton) {
        int n = an->skeleton->boneCount;
        for (int i = 0; i < n && i < MAX_BONES; i++) {
            an->fromT[i] = an->poseT[i]; an->fromS[i] = an->poseS[i]; an->fromR[i] = an->poseR[i];
        }
        an->fadeActive = true;
    } else {
        an->fadeActive = false;
    }
    an->fadeClip     = -1;
    an->curClip      = idx;
    an->curTime      = 0.f;
    an->fadeTime     = 0.f;
    an->fadeDuration = (fade > 0.f) ? fade : 0.001f;
    an->playing      = true;
}

void stopAnim(Animator* an) { an->playing = false; }

// =============================================================================
// updateAnim — advance time, sample keyframes, compute bone matrices
// =============================================================================

// Sample a single bone's SRT at fractional frame t, interpolating keys[f0..f1]
static void sampleBone(const AnimClip* cl, int boneIdx, float frameFrac,
                       Vec3* outT, Quat* outR, Vec3* outS)
{
    int fc = cl->frameCount;
    if (fc <= 0) { *outT={0,0,0}; *outR={0,0,0,1}; *outS={1,1,1}; return; }

    int   f0 = (int)frameFrac % fc;
    int   f1 = (f0 + 1) % fc;
    float t  = frameFrac - (float)(int)frameFrac;

    if (!cl->keys) { *outT={0,0,0}; *outR={0,0,0,1}; *outS={1,1,1}; return; }
    const Keyframe& k0 = cl->kf(boneIdx, f0);
    const Keyframe& k1 = cl->kf(boneIdx, f1);

    *outT = vec3Lerp (k0.t, k1.t, t);
    *outR = quatNlerp(k0.r, k1.r, t);
    *outS = vec3Lerp (k0.s, k1.s, t);
}

void updateAnim(Animator* an, float dt) {
    if (!an->playing || an->curClip < 0 || !an->skeleton) return;

    Skeleton* sk = an->skeleton;

    // Advance time
    const AnimClip* curCl = &an->clips[an->curClip];
    float interval = (curCl->fps > 0.f) ? (1.f / curCl->fps) : (1.f/30.f);
    float speed = (an->playbackSpeed != 0.f) ? an->playbackSpeed : 1.f;
    an->curTime += dt * speed;
    float totalDur = curCl->frameCount * interval;

    if (curCl->loop) {
        if (totalDur > 0.f) {
            while (an->curTime >= totalDur) an->curTime -= totalDur;
        }
    } else {
        if (an->curTime >= totalDur) {
            an->curTime = totalDur - interval * 0.001f;
            an->playing = false;
        }
    }

    // Advance the transition (blend weight eased with smoothstep)
    float fadeBlend = 1.f;   // 1 = fully on the current clip
    if (an->fadeActive) {
        an->fadeTime += dt;
        float u = an->fadeTime / an->fadeDuration;
        if (u >= 1.f) { u = 1.f; an->fadeActive = false; }
        fadeBlend = u * u * (3.f - 2.f * u);
    }

    float curFrameFrac = an->curTime / interval;

    // ── Advance each overlay layer's own clock, transition and weight ─────────
    for (int L = 0; L < MAX_ANIM_LAYERS; L++) {
        AnimLayer& ly = an->layers[L];
        if (!ly.configured) continue;
        if (ly.weightFading) {
            ly.weightTime += dt;
            float u = ly.weightDuration > 0.f ? ly.weightTime / ly.weightDuration : 1.f;
            if (u >= 1.f) { u = 1.f; ly.weightFading = false; }
            float startW = ly.weight;   // eased toward target from wherever it currently is
            (void)startW;
            ly.weight = ly.weight + (ly.targetWeight - ly.weight) * (u * u * (3.f - 2.f * u));
            if (u >= 1.f) ly.weight = ly.targetWeight;
        }
        if (ly.clipIdx >= 0 && ly.playing) {
            const AnimClip& lc = an->clips[ly.clipIdx];
            float li = (lc.fps > 0.f) ? (1.f / lc.fps) : (1.f / 30.f);
            ly.curTime += dt * speed;
            float ldur = lc.frameCount * li;
            if (lc.loop) { if (ldur > 0.f) while (ly.curTime >= ldur) ly.curTime -= ldur; }
            else if (ly.curTime >= ldur) { ly.curTime = ldur - li * 0.001f; ly.playing = false; }
        }
        if (ly.fadeActive) {
            ly.fadeTime += dt;
            float u = ly.fadeDuration > 0.f ? ly.fadeTime / ly.fadeDuration : 1.f;
            if (u >= 1.f) ly.fadeActive = false;
        }
    }

    // ── Compute world-space bone matrices (forward hierarchy pass) ────────────
    for (int i = 0; i < sk->boneCount; i++) {
        Vec3 t, s;  Quat r;

        sampleBone(curCl, i, curFrameFrac, &t, &r, &s);

        // Blend from the snapshot taken when the transition started
        if (an->fadeActive) {
            t = vec3Lerp (an->fromT[i], t, fadeBlend);
            s = vec3Lerp (an->fromS[i], s, fadeBlend);
            r = quatNlerp(an->fromR[i], r, fadeBlend);
        }
        // ── Overlay layers: combine onto the base pose for their masked bones ──
        for (int L = 0; L < MAX_ANIM_LAYERS; L++) {
            AnimLayer& ly = an->layers[L];
            if (!ly.configured || ly.weight <= 0.001f || ly.clipIdx < 0 || !ly.included[i]) continue;
            const AnimClip& lc = an->clips[ly.clipIdx];
            float li = (lc.fps > 0.f) ? (1.f / lc.fps) : (1.f / 30.f);
            Vec3 lt, ls; Quat lr;
            sampleBone(&lc, i, ly.curTime / li, &lt, &lr, &ls);
            if (ly.fadeActive) {
                float u = ly.fadeDuration > 0.f ? ly.fadeTime / ly.fadeDuration : 1.f;
                if (u > 1.f) u = 1.f;
                float eu = u * u * (3.f - 2.f * u);
                lt = vec3Lerp (ly.fromT[i], lt, eu);
                ls = vec3Lerp (ly.fromS[i], ls, eu);
                lr = quatNlerp(ly.fromR[i], lr, eu);
            }
            ly.poseT[i] = lt; ly.poseS[i] = ls; ly.poseR[i] = lr;   // remembered for this layer's next transition

            if (ly.additive) {
                // Delta relative to the bone's REST pose, added on top of the base pose
                // at `ly.weight` (standard additive-animation formula — see
                // Animation3D.h's AnimLayer comment). Weight 0 -> no change, 1 -> full delta.
                Bone* rb = &sk->bones[i];
                Vec3 dT = { lt.x - rb->restT.x, lt.y - rb->restT.y, lt.z - rb->restT.z };
                Vec3 dS = { rb->restS.x > 1e-6f ? ls.x / rb->restS.x : 1.f,
                            rb->restS.y > 1e-6f ? ls.y / rb->restS.y : 1.f,
                            rb->restS.z > 1e-6f ? ls.z / rb->restS.z : 1.f };
                Quat dR = quatMul(lr, quatConj(rb->restR));
                Quat dRw = quatNlerp({0,0,0,1}, dR, ly.weight);
                t = vec3Add(t, vec3Scale(dT, ly.weight));
                s = { s.x * (1.f + (dS.x - 1.f) * ly.weight), s.y * (1.f + (dS.y - 1.f) * ly.weight), s.z * (1.f + (dS.z - 1.f) * ly.weight) };
                r = quatMul(dRw, r);
            } else {
                // Override: blend the masked bone FROM the base pose TO the layer's pose.
                t = vec3Lerp (t, lt, ly.weight);
                s = vec3Lerp (s, ls, ly.weight);
                r = quatNlerp(r, lr, ly.weight);
            }
        }

        an->poseT[i] = t; an->poseS[i] = s; an->poseR[i] = r;     // remembered for the next transition

        Mat4 local;
        mat4FromSRT(&local, s, r, t);

        Bone* b = &sk->bones[i];
        // Same non-topological-order guard as the bind-pose pass above.
        // an->boneWorld is initialized to identity once in initAnimator()
        // and persists frame-to-frame, so this path can't read raw
        // uninitialized stack garbage like the bind-pose one could — but a
        // rig that violates parent-before-child ordering would still
        // silently use either identity or a stale previous-frame value for
        // the "parent", which is still wrong. Guard it the same way.
        if (b->parentIdx < 0) {
            mat4Mul(&an->boneWorld[i], &sk->rootAncTransform, &local);
        } else if (b->parentIdx >= i || b->parentIdx >= MAX_BONES) {
            an->boneWorld[i] = local;
        } else {
            mat4Mul(&an->boneWorld[i], &an->boneWorld[b->parentIdx], &local);
        }

        // Skinning matrix = world * invBind
        mat4Mul(&an->skinMat[i], &an->boneWorld[i], &b->invBind);
    }
    an->poseValid = true;
}

// =============================================================================
// applySkinning — CPU skinning pass
// Transforms each SkinVertex from bind pose into current world pose.
// outVerts layout: x y z  nx ny nz  u v  (8 floats per vertex, matches GPUVert)
// =============================================================================
void applySkinning(const Animator* an,
                   const SkinVertex* srcVerts, int vertCount,
                   float* outVerts)
{
    const int boneCount = an->skeleton ? an->skeleton->boneCount : 0;   // hoisted out of the vertex loop
    for (int vi = 0; vi < vertCount; vi++) {
        const SkinVertex& sv = srcVerts[vi];
        Vec3 pBind = {sv.x, sv.y, sv.z};
        Vec3 nBind = {sv.nx, sv.ny, sv.nz};
        Vec3 pOut  = {0,0,0};
        Vec3 nOut  = {0,0,0};
        float totalWeight = 0.f;

        for (int wi = 0; wi < WEIGHTS_PER_VERT; wi++) {
            float w = sv.weight[wi];
            if (w < 1e-5f) continue;
            int   bi = sv.boneIdx[wi];
            if (bi < 0 || bi >= boneCount) continue;
            const float* m = an->skinMat[bi].m;
            // PERF: inlined point + normal transform. The old code called
            // mat4TransformNormal(), which normalised the result once PER
            // WEIGHT (up to 4 sqrt+div per vertex) and then this function
            // normalised the blend again below. The final normalise is the
            // one that matters; blending the un-normalised rotated normals
            // and normalising once gives the same result for the rigid /
            // uniformly-scaled bone matrices skeletal rigs use.
            pOut.x += (m[0]*pBind.x + m[4]*pBind.y + m[8] *pBind.z + m[12])*w;
            pOut.y += (m[1]*pBind.x + m[5]*pBind.y + m[9] *pBind.z + m[13])*w;
            pOut.z += (m[2]*pBind.x + m[6]*pBind.y + m[10]*pBind.z + m[14])*w;
            nOut.x += (m[0]*nBind.x + m[4]*nBind.y + m[8] *nBind.z)*w;
            nOut.y += (m[1]*nBind.x + m[5]*nBind.y + m[9] *nBind.z)*w;
            nOut.z += (m[2]*nBind.x + m[6]*nBind.y + m[10]*nBind.z)*w;
            totalWeight += w;
        }

        // BUG FIX: vertices from a primitive with no joint/weight data of
        // its own (see the loaders/GltfLoader.h pushVert() fix — they now still
        // get a slot here instead of falling out of the buffer entirely)
        // have totalWeight == 0. Previously nothing handled this case, so
        // pOut/nOut stayed at their {0,0,0} initial value — every one of
        // those vertices would render collapsed onto the origin, which
        // would look exactly like the mesh corruption reported here. Fall
        // back to the unskinned bind pose for them instead.
        if (totalWeight < 1e-5f) {
            pOut = pBind;
            nOut = nBind;
        } else {
            // Renormalise blended normal
            nOut = vec3Norm(nOut);
        }

        float* out = outVerts + vi * 8;
        out[0]=pOut.x; out[1]=pOut.y; out[2]=pOut.z;
        out[3]=nOut.x; out[4]=nOut.y; out[5]=nOut.z;
        out[6]=sv.u;   out[7]=sv.v;
    }
}

} // namespace Anim3D

// =============================================================================
// Extended API implementations
// =============================================================================

namespace Anim3D {




void setAnimSpeed(Animator* an, float speed) {
    if (an) an->playbackSpeed = speed;
}

const char* getCurrentClip(const Animator* an) {
    if (!an || an->curClip < 0 || an->curClip >= an->clipCount) return "";
    return an->clips[an->curClip].name;
}

float getAnimTime(const Animator* an) {
    return an ? an->curTime : 0.f;
}

float getAnimLength(const Animator* an) {
    if (!an || an->curClip < 0) return 0.f;
    const AnimClip* cl = &an->clips[an->curClip];
    return (cl->fps > 0.f) ? (cl->frameCount / cl->fps) : 0.f;
}


bool isAnimFinished(const Animator* an) {
    if (!an || an->curClip < 0) return false;
    const AnimClip* cl = &an->clips[an->curClip];
    if (cl->loop) return false;
    float totalDur = (cl->fps > 0.f) ? (cl->frameCount / cl->fps) : 0.f;
    return (!an->playing && an->curTime >= totalDur - 0.001f);
}

Mat4 getBoneWorldMatrix(const Animator* an, const char* boneName) {
    Mat4 id; mat4Identity(&id);
    if (!an || !an->skeleton) return id;
    int idx = an->skeleton->findBone(boneName);
    if (idx < 0) return id;
    return an->boneWorld[idx];
}


} // namespace Anim3D
