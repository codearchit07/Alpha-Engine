// =============================================================================
// io/FileSystem.cpp — see io/FileSystem.h for the full design rationale
// =============================================================================
#include "io/FileSystem.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#define TAG "FileSystem"
#include "foundation/Log.h"

namespace FileSystem {

namespace {

struct ManifestEntry {
    char virtualPath[128];
    char realPath[192];
};

const int kMaxEntries = 128;
ManifestEntry gEntries[kMaxEntries];
int           gEntryCount = 0;
AAssetManager* gMgr = nullptr;
bool          gInitialized = false;

// ── Minimal flat "string":"string" object parser ─────────────────────────
// manifest.json is deliberately simple — one flat object, string keys,
// string values, no nesting/numbers/booleans/arrays — so it doesn't need
// anything like EngineSettings's fuller JSON parser. Handles \" and \\ escapes
// inside strings; nothing else needs escaping for a path.
const char* skipWS(const char* p) {
    while (*p && (*p==' '||*p=='\t'||*p=='\r'||*p=='\n'||*p==',')) p++;
    return p;
}

// Reads one quoted string starting at *p (which must point at the opening
// '"'), unescaping \" and \\ into out (size outCap). Returns a pointer just
// past the closing '"', or nullptr on malformed input (unterminated string).
const char* readQuotedString(const char* p, char* out, int outCap) {
    if (*p != '"') return nullptr;
    p++;
    int i = 0;
    while (*p && *p != '"') {
        char c = *p;
        if (c == '\\' && p[1]) { p++; c = *p; }
        if (i < outCap - 1) out[i++] = c;
        p++;
    }
    if (*p != '"') return nullptr; // unterminated
    out[i] = '\0';
    return p + 1;
}

bool parseManifest(const char* json) {
    const char* p = json;
    while (*p && *p != '{') p++;
    if (!*p) { LOGE("manifest.json: no top-level '{' found"); return false; }
    p++; // step inside root object
    p = skipWS(p);

    gEntryCount = 0;
    while (*p && *p != '}' && gEntryCount < kMaxEntries) {
        ManifestEntry& e = gEntries[gEntryCount];
        p = readQuotedString(p, e.virtualPath, sizeof(e.virtualPath));
        if (!p) { LOGE("manifest.json: malformed key near byte %d", (int)(p - json)); return false; }
        p = skipWS(p);
        if (*p != ':') { LOGE("manifest.json: expected ':' after key '%s'", e.virtualPath); return false; }
        p++; p = skipWS(p);
        p = readQuotedString(p, e.realPath, sizeof(e.realPath));
        if (!p) { LOGE("manifest.json: malformed value for key '%s'", e.virtualPath); return false; }
        p = skipWS(p);
        gEntryCount++;
    }
    return true;
}

const ManifestEntry* findEntry(const char* resPath) {
    for (int i = 0; i < gEntryCount; i++)
        if (strcmp(gEntries[i].virtualPath, resPath) == 0) return &gEntries[i];
    return nullptr;
}

bool isAssetTarget(const char* realPath) {
    return strncmp(realPath, "assets://", 9) == 0;
}

// Shared resolver used by readFile/openAsset/writeFile/openForAppend.
// Manifest hit -> use its mapping. Manifest miss -> fall back to
// assets://<resPath with "res://" stripped> (see usesFallbackResolution's
// doc comment in io/FileSystem.h for why). outPath receives either the
// assets-relative path (isAsset=true) or the full device path (isAsset=false).
void resolve(const char* resPath, bool* isAsset, char* outPath, int outCap) {
    const ManifestEntry* e = findEntry(resPath);
    if (e) {
        *isAsset = isAssetTarget(e->realPath);
        const char* src = *isAsset ? e->realPath + 9 : e->realPath;
        strncpy(outPath, src, outCap - 1); outPath[outCap - 1] = '\0';
        return;
    }
    const char* rel = resPath;
    if (strncmp(rel, "res://", 6) == 0) rel += 6;
    *isAsset = true;
    strncpy(outPath, rel, outCap - 1); outPath[outCap - 1] = '\0';

}

} // anonymous namespace

bool usesFallbackResolution(const char* resPath) {
    return findEntry(resPath) == nullptr;
}

FILE* openRawForRead(const char* devicePath) {
    LOGI("openRawForRead: %s", devicePath);
    FILE* f = fopen(devicePath, "rb");
    if (!f) LOGE("openRawForRead: could not open '%s'", devicePath);
    return f;
}

AAsset* openAsset(const char* resPath) {
    if (!gInitialized) { LOGE("openAsset('%s'): FileSystem::init() was never called (or failed)", resPath); return nullptr; }
    bool isAsset; char realPath[256];
    resolve(resPath, &isAsset, realPath, sizeof(realPath));
    if (!isAsset) { LOGE("openAsset('%s'): resolves to a device path, not an APK asset — use readFile/openRawForRead instead", resPath); return nullptr; }
    AAsset* a = AAssetManager_open(gMgr, realPath, AASSET_MODE_STREAMING);
    if (!a) {   // once per path: several characters may ask for the same missing file
        static char sSeen[16][128]; static int sN = 0; bool seen = false;
        for (int i = 0; i < sN && i < 16; i++) if (!strcmp(sSeen[i], resPath)) { seen = true; break; }
        if (!seen) { if (sN < 16) strncpy(sSeen[sN++], resPath, 127); LOGE("openAsset('%s'): asset '%s' not found", resPath, realPath); }
    }
    return a;
}

bool init(AAssetManager* mgr) {
    gMgr = mgr;
    if (!mgr) { LOGE("init: null AAssetManager"); return false; }

    // manifest.json is the one hardcoded path in the whole system — it has
    // to be, since it's what defines every other virtual->real mapping.
    // Always loaded from assets (never device storage): it ships with the
    // app, not something a user/tester edits on-device.
    AAsset* a = AAssetManager_open(mgr, "manifest.json", AASSET_MODE_STREAMING);
    if (!a) { LOGE("init: could not open assets/manifest.json"); return false; }
    off_t sz = AAsset_getLength(a);
    char* buf = (char*)malloc(sz + 1);
    if (!buf) { AAsset_close(a); LOGE("init: out of memory reading manifest.json (%ld bytes)", (long)sz); return false; }
    AAsset_read(a, buf, sz);
    buf[sz] = '\0';
    AAsset_close(a);

    bool ok = parseManifest(buf);
    free(buf);
    if (!ok) return false;

    gInitialized = true;
    LOGI("Loaded manifest.json: %d mapping(s)", gEntryCount);
    for (int i = 0; i < gEntryCount; i++)
        LOGI("  %s -> %s", gEntries[i].virtualPath, gEntries[i].realPath);
    return true;
}


bool readFile(const char* resPath, char** outBuf, int* outSize, bool nullTerminate) {
    if (!gInitialized) { LOGE("readFile('%s'): FileSystem::init() was never called (or failed)", resPath); return false; }
    bool isAsset; char realPath[256];
    resolve(resPath, &isAsset, realPath, sizeof(realPath));

    if (isAsset) {
        AAsset* a = AAssetManager_open(gMgr, realPath, AASSET_MODE_STREAMING);
        if (!a) { LOGE("readFile('%s'): asset '%s' not found", resPath, realPath); return false; }
        off_t sz = AAsset_getLength(a);
        char* buf = (char*)malloc(sz + (nullTerminate ? 1 : 0));
        if (!buf) { AAsset_close(a); LOGE("readFile('%s'): out of memory (%ld bytes)", resPath, (long)sz); return false; }
        AAsset_read(a, buf, sz);
        if (nullTerminate) buf[sz] = '\0';
        AAsset_close(a);
        *outBuf = buf; *outSize = (int)sz;
        return true;
    } else {
        FILE* f = fopen(realPath, "rb");
        if (!f) { LOGE("readFile('%s'): could not open device path '%s'", resPath, realPath); return false; }
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        char* buf = (char*)malloc(sz + (nullTerminate ? 1 : 0));
        if (!buf) { fclose(f); LOGE("readFile('%s'): out of memory (%ld bytes)", resPath, sz); return false; }
        size_t got = fread(buf, 1, sz, f);
        fclose(f);
        if (nullTerminate) buf[got] = '\0';
        *outBuf = buf; *outSize = (int)got;
        return true;
    }
}

void freeBuffer(char* buf) {
    free(buf);
}

bool writeFile(const char* resPath, const void* data, size_t size) {
    if (!gInitialized) { LOGE("writeFile('%s'): FileSystem::init() was never called (or failed)", resPath); return false; }
    const ManifestEntry* e = findEntry(resPath);
    if (!e) { LOGE("writeFile('%s'): no manifest entry for this path", resPath); return false; }
    if (isAssetTarget(e->realPath)) { LOGE("writeFile('%s'): target is assets:// (read-only, inside the APK)", resPath); return false; }

    FILE* f = fopen(e->realPath, "wb");
    if (!f) { LOGE("writeFile('%s'): could not open device path '%s' for write", resPath, e->realPath); return false; }
    size_t written = fwrite(data, 1, size, f);
    fclose(f);
    if (written != size) { LOGE("writeFile('%s'): short write (%zu of %zu bytes)", resPath, written, size); return false; }
    return true;
}

FILE* openForAppend(const char* resPath) {
    if (!gInitialized) { LOGE("openForAppend('%s'): FileSystem::init() was never called (or failed)", resPath); return nullptr; }
    const ManifestEntry* e = findEntry(resPath);
    if (!e) { LOGE("openForAppend('%s'): no manifest entry for this path", resPath); return nullptr; }
    if (isAssetTarget(e->realPath)) { LOGE("openForAppend('%s'): target is assets:// (read-only, inside the APK)", resPath); return nullptr; }

    FILE* f = fopen(e->realPath, "a");
    if (!f) LOGE("openForAppend('%s'): could not open device path '%s'", resPath, e->realPath);
    return f;
}

bool assetRead(const char* assetPath, std::string& out) {
    if (!gMgr || !assetPath) return false;
    AAsset* a = AAssetManager_open(gMgr, assetPath, AASSET_MODE_STREAMING);
    if (!a) return false;
    const off_t n = AAsset_getLength(a);
    out.resize((size_t)n);
    int got = n > 0 ? AAsset_read(a, &out[0], (size_t)n) : 0;
    AAsset_close(a);
    if (got != (int)n) { out.clear(); return false; }
    return true;
}

bool assetList(const char* assetDir, std::vector<std::string>& files) {
    files.clear();
    if (!gMgr || !assetDir) return false;
    AAssetDir* d = AAssetManager_openDir(gMgr, assetDir);
    if (!d) return false;
    while (const char* n = AAssetDir_getNextFileName(d)) files.push_back(n);
    AAssetDir_close(d);
    return !files.empty();
}

bool assetExists(const char* assetPath) {
    if (!gMgr || !assetPath) return false;
    AAsset* a = AAssetManager_open(gMgr, assetPath, AASSET_MODE_UNKNOWN);
    if (a) { AAsset_close(a); return true; }
    std::vector<std::string> f;
    return assetList(assetPath, f);                    // a directory that has files
}

} // namespace FileSystem
