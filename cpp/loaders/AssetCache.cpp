// =============================================================================
// engine/AssetCache.cpp  —  Binary image & mesh GPU-data disk cache
// =============================================================================
#include "AssetCache.h"
#include "foundation/MemoryManager.h"
#include "io/FileSystem.h"
#include "io/AtomicFile.h"
#include <android/log.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>

#define AC_TAG  "AssetCache"
#define AC_LOGI(...) __android_log_print(ANDROID_LOG_INFO,  AC_TAG, __VA_ARGS__)
#define AC_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, AC_TAG, __VA_ARGS__)

static char gImageDir[512] = "";
static char gModelDir[512] = "";
static int  gImgHits=0, gImgMiss=0, gMdlHits=0, gMdlMiss=0;

// ── dir creation with public chmod ───────────────────────────────────────────
static void mkdirp_public(const char* path) {
    char tmp[512];
    strncpy(tmp, path, sizeof(tmp)-1); tmp[sizeof(tmp)-1]='\0';
    for (char* p = tmp+1; *p; p++) {
        if (*p=='/') { *p='\0'; mkdir(tmp,0777); chmod(tmp,0777); *p='/'; }
    }
    mkdir(tmp, 0777); chmod(tmp, 0777);
}

static uint64_t fnv64(const char* s) {
    uint64_t h = 14695981039346656037ULL;
    for (; *s; s++) { h ^= (uint8_t)*s; h *= 1099511628211ULL; }
    return h;
}
static bool fileValid(const char* p) {
    struct stat st; return stat(p,&st)==0 && st.st_size>=16;
}
static void imgPath(const char* src, char* out, size_t sz) {
    snprintf(out, sz, "%s/%016llx.img", gImageDir,
             (unsigned long long)fnv64(src));
}
static void mdlPath(const char* src, char* out, size_t sz) {
    snprintf(out, sz, "%s/%016llx.mdl", gModelDir,
             (unsigned long long)fnv64(src));
}

#pragma pack(push,1)
struct ImgFileHeader { uint32_t magic,version,width,height,glFormat,dataBytes; };
struct MdlFileHeader { uint32_t magic,version,vertCount,skinVertCount,partCount,matCount; };
#pragma pack(pop)

static constexpr uint32_t kImgMagic=0x494D4743u, kMdlMagic=0x4D444C43u;
static constexpr uint32_t kImgVersion=3u, kMdlVersion=4u; // bump forces old stale files to rebuild

// =============================================================================
void AssetCache_init(const char* basePath) {
    snprintf(gImageDir,sizeof(gImageDir),"%s/files/Image",  basePath);
    snprintf(gModelDir,sizeof(gModelDir),"%s/files/Models", basePath);
    mkdirp_public(gImageDir);
    mkdirp_public(gModelDir);
    AC_LOGI("Image cache: %s", gImageDir);
    AC_LOGI("Model cache: %s", gModelDir);
}
void AssetCache_destroy() { AssetCache_logStats(); }
void AssetCache_logStats() {
    AC_LOGI("Image: hits=%d miss=%d | Mesh: hits=%d miss=%d",
            gImgHits, gImgMiss, gMdlHits, gMdlMiss);
}

// =============================================================================
// Image API
// =============================================================================
bool AssetCache_hasImage(const char* src) {
    char p[600]; imgPath(src,p,sizeof(p)); return fileValid(p);
}

bool AssetCache_saveImage(const char* src,
                           uint32_t w, uint32_t h, GLenum fmt,
                           const void* pixels, uint32_t bytes)
{
    char p[600]; imgPath(src,p,sizeof(p));
    AtomicFile::Writer aw;   // temp file + rename (see io/AtomicFile.h)
    if (!AtomicFile::open(p, aw)) { AC_LOGE("Could not create temp file for: %s",p); return false; }
    ImgFileHeader hdr={kImgMagic,kImgVersion,w,h,(uint32_t)fmt,bytes};
    bool ok=(fwrite(&hdr,sizeof(hdr),1,aw.f)==1)&&(fwrite(pixels,1,bytes,aw.f)==bytes);
    if (!AtomicFile::commit(aw, ok)) { AC_LOGE("Write failed: %s",p); return false; }
    AC_LOGI("Saved image '%s' %ux%u %uB", src, w, h, bytes);
    return true;
}

bool AssetCache_loadImage(const char* src, CachedImage* out) {
    char p[600]; imgPath(src,p,sizeof(p));
    FILE* f = FileSystem::openRawForRead(p);
    if (!f) { gImgMiss++; return false; }
    ImgFileHeader hdr;
    if (fread(&hdr,sizeof(hdr),1,f)!=1||hdr.magic!=kImgMagic||
        hdr.version!=kImgVersion||hdr.dataBytes==0) {
        fclose(f); remove(p); gImgMiss++; return false;
    }
    out->width=hdr.width; out->height=hdr.height;
    out->glFormat=(GLenum)hdr.glFormat; out->dataBytes=hdr.dataBytes;
    // Use TrackedHeap — caller must MM_FREE(out->pixels)
    out->pixels = gHeap.alloc(hdr.dataBytes);
    if (!out->pixels) { fclose(f); gImgMiss++; return false; }
    if (fread(out->pixels,1,hdr.dataBytes,f)!=hdr.dataBytes) {
        MM_FREE(out->pixels); out->pixels=nullptr;
        fclose(f); remove(p); gImgMiss++; return false;
    }
    fclose(f);
    gImgHits++;
    AC_LOGI("HIT image '%s' [%ux%u]", src, hdr.width, hdr.height);
    return true;
}

// =============================================================================
// Mesh API
// =============================================================================
bool AssetCache_hasMesh(const char* src) {
    char p[600]; mdlPath(src,p,sizeof(p)); return fileValid(p);
}

bool AssetCache_saveMesh(const char* src, const CachedMesh* m) {
    if (!m||m->vertCount<=0) return false;
    char p[600]; mdlPath(src,p,sizeof(p));
    AtomicFile::Writer aw;   // temp file + rename (see io/AtomicFile.h)
    if (!AtomicFile::open(p, aw)) { AC_LOGE("Could not create temp file for: %s",p); return false; }
    FILE* f = aw.f;
    MdlFileHeader hdr={kMdlMagic,kMdlVersion,
                       (uint32_t)m->vertCount,(uint32_t)m->skinVertCount,
                       (uint32_t)m->partCount,(uint32_t)m->matCount};
    bool ok=true;
    ok=ok&&(fwrite(&hdr,sizeof(hdr),1,f)==1);
    ok=ok&&(fwrite(m->verts, sizeof(CachedVert),    m->vertCount, f)==(size_t)m->vertCount);
    if (ok&&m->skinVertCount>0&&m->skinVerts)
        ok=ok&&(fwrite(m->skinVerts,sizeof(CachedSkinVert),m->skinVertCount,f)==(size_t)m->skinVertCount);
    ok=ok&&(fwrite(m->parts, sizeof(CachedMeshPart),m->partCount, f)==(size_t)m->partCount);
    ok=ok&&(fwrite(m->mats,  sizeof(CachedMat),     m->matCount,  f)==(size_t)m->matCount);
    if (!AtomicFile::commit(aw, ok)) { AC_LOGE("Write failed: %s",p); return false; }
    AC_LOGI("Saved mesh '%s' verts=%d parts=%d", src, m->vertCount, m->partCount);
    return true;
}

bool AssetCache_loadMesh(const char* src, CachedMesh* out) {
    char p[600]; mdlPath(src,p,sizeof(p));
    FILE* f = FileSystem::openRawForRead(p);
    if (!f) { gMdlMiss++; return false; }
    MdlFileHeader hdr;
    if (fread(&hdr,sizeof(hdr),1,f)!=1||hdr.magic!=kMdlMagic||
        hdr.version!=kMdlVersion||hdr.vertCount==0) {
        fclose(f); remove(p); gMdlMiss++; return false;
    }
    memset(out,0,sizeof(*out));
    out->vertCount=(int)hdr.vertCount; out->skinVertCount=(int)hdr.skinVertCount;
    out->partCount=(int)hdr.partCount; out->matCount=(int)hdr.matCount;

    // All allocations via TrackedHeap — caller calls AssetCache_freeMesh()
#define AC_ALLOC(field,Type,count) \
    out->field=(Type*)gHeap.alloc(sizeof(Type)*(count)); \
    if(!out->field){AC_LOGE("OOM mesh '%s' " #field,src); \
                    fclose(f);AssetCache_freeMesh(out);gMdlMiss++;return false;}

    AC_ALLOC(verts, CachedVert,     hdr.vertCount);
    AC_ALLOC(parts, CachedMeshPart, hdr.partCount);
    AC_ALLOC(mats,  CachedMat,      hdr.matCount);
    if (hdr.skinVertCount>0) { AC_ALLOC(skinVerts, CachedSkinVert, hdr.skinVertCount); }
#undef AC_ALLOC

    bool ok=true;
    ok=ok&&(fread(out->verts, sizeof(CachedVert),    hdr.vertCount,f)==hdr.vertCount);
    if (ok&&hdr.skinVertCount>0)
        ok=ok&&(fread(out->skinVerts,sizeof(CachedSkinVert),hdr.skinVertCount,f)==hdr.skinVertCount);
    ok=ok&&(fread(out->parts, sizeof(CachedMeshPart),hdr.partCount,f)==hdr.partCount);
    ok=ok&&(fread(out->mats,  sizeof(CachedMat),     hdr.matCount, f)==hdr.matCount);
    fclose(f);

    if (!ok) {
        AC_LOGE("Read error '%s' — removing",p);
        AssetCache_freeMesh(out); remove(p); gMdlMiss++; return false;
    }
    gMdlHits++;
    AC_LOGI("HIT mesh '%s' verts=%d parts=%d mats=%d", src, out->vertCount, out->partCount, out->matCount);
    return true;
}

void AssetCache_freeMesh(CachedMesh* m) {
    if (!m) return;
    MM_FREE(m->verts);     m->verts=nullptr;
    MM_FREE(m->skinVerts); m->skinVerts=nullptr;
    MM_FREE(m->parts);     m->parts=nullptr;
    MM_FREE(m->mats);      m->mats=nullptr;
    m->vertCount=m->skinVertCount=m->partCount=m->matCount=0;
}

void AssetCache_deleteMesh(const char* src) {
    char p[600]; mdlPath(src, p, sizeof(p));
    remove(p);
    AC_LOGI("[AssetCache] deleted stale .mdl for '%s'", src);
}
