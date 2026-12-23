// =============================================================================
// io/FileSystem.h — centralized virtual file access
// =============================================================================
// PURPOSE: every other file-access call site in this engine (AAssetManager_open,
// fopen, etc. — grep the codebase, there are over a dozen) talks to a real
// path directly. That means the real location of every asset is scattered
// across the whole engine, hardcoded at every call site. This module is meant
// to replace all of that: code asks for a virtual path like
// "res://engine_config.toml", and THIS is the only place that knows where that
// actually lives — inside the APK's assets, or on device storage, or
// (later) somewhere else entirely, without any caller needing to change.
//
// MANIFEST: real locations are declared once, in assets/manifest.json:
//   {
//     "res://global/shader.vs": "assets://shader_global.vs",
//     "res://engine_config.toml":         "assets://engine_config.toml",
//     "res://GL_Dump.log":      "/storage/emulated/0/GL_Dump.log"
//   }
// A manifest value is either "assets://<path>" (read from the APK's assets
// via AAssetManager — always read-only) or a literal device path (read
// AND write via normal POSIX file I/O). manifest.json itself is the one
// hardcoded path in the whole system — it has to be, since it's what
// defines every other mapping — and is always loaded from assets.
//
// CURRENT MIGRATION STATE (honest, not "done everywhere"): EngineSettings.cpp
// (engine_config.toml + weapon.cfg) and render/GLStateDump.h (GL_Dump.log) have been
// migrated to go through this. The dozen+ other AAssetManager_open/fopen
// call sites elsewhere (TextureCache, ProgramCache, AssetCache, LightSystem,
// scene/mesh loading in world/*.cpp and render/*.cpp, the UI's image loading, the
// shader-cache system) have NOT been migrated yet — that's real remaining
// work, not something this header silently claims to have done.
// =============================================================================
#pragma once

#include <android/asset_manager.h>
#include <cstddef>
#include <cstdio>   // FILE — openForAppend/openRawForRead return FILE*
#include <string>
#include <vector>

namespace FileSystem {

// Must be called exactly once, at startup, before any other FileSystem
// call — app/AndroidEntry.cpp's onStart() does this right after gAssetMgr is valid.
// Loads and parses assets/manifest.json. Returns false (logged) if the
// manifest itself can't be opened/parsed; every other FileSystem call
// simply fails closed (returns false) until this has succeeded.
bool init(AAssetManager* mgr);


// Reads the ENTIRE contents of resPath into a newly heap-allocated buffer
// (NOT null-terminated by default unless nullTerminate=true — most callers
// in this codebase treat config files as C strings, so it defaults on).
// Works for both assets:// and device-path manifest targets. On failure
// (unmapped path, missing file, read error) returns false and leaves
// outBuf/outSize untouched; always logs the specific reason.
// Caller owns the returned buffer — free it with FileSystem::freeBuffer().
bool readFile(const char* resPath, char** outBuf, int* outSize, bool nullTerminate = true);
void freeBuffer(char* buf);

// Overwrites resPath's full contents. Only valid for manifest targets that
// resolve to a real device path — assets:// is inside the APK and is
// always read-only, so this returns false (logged) for those.
bool writeFile(const char* resPath, const void* data, size_t size);

// Opens resPath for streaming append (FILE*), for callers that build a
// file incrementally with fprintf/fwrite rather than one buffer — the
// only current example is render/GLStateDump.h, which appends one dump section
// at a time across many calls. Same assets:// restriction as writeFile:
// returns nullptr for a read-only target. Caller is responsible for
// fclose()'ing the returned handle.
FILE* openForAppend(const char* resPath);

// Opens resPath as a live AAsset* handle for callers that need
// streaming/seek semantics on the underlying APK asset rather than a
// single full-buffer read (e.g. glTF sub-buffer loading). Only valid for
// manifest targets that resolve to assets:// — returns nullptr (logged)
// for a device-path target, since those aren't AAssets at all.
// Caller must AAsset_close() the returned handle.
AAsset* openAsset(const char* resPath);

// Direct APK-asset access by plain asset path ("modules/lang/List.gsrc"), bypassing the manifest. Quiet: a miss is not an
// error and nothing is logged (the script VM probes many candidate paths while resolving an `import`). Used for the VM's
// `assets://` virtual files (assets://modules/..., see Runtime/ScriptBridge.cpp).
bool assetExists(const char* assetPath);                                  // a file, or a directory that has files
bool assetRead(const char* assetPath, std::string& out);                  // the whole file
// Files directly inside an asset directory (the NDK lists files only, not sub-directories). false when it has none.
bool assetList(const char* assetDir, std::vector<std::string>& files);

// Any resPath with no manifest entry falls back to assets://<resPath>
// (after stripping a leading "res://" if present) automatically. This is
// what makes dynamically-named content — a texture or sub-mesh whose
// filename is only known once a .scene/.gltf/material file has actually
// been parsed at runtime — work without hand-declaring every possible
// asset in the manifest ahead of time. The manifest is for OVERRIDES
// (things that live somewhere other than the default assets folder, or
// need a different real name) and for fixed, load-order-critical files;
// everything else resolves by this convention. Logged at LOGI level (not
// an error) the first time each fallback path is used, so unmapped
// accesses are visible without being treated as failures.
bool usesFallbackResolution(const char* resPath);

// Raw device-path passthrough — for callers whose "file" is a computed
// cache entry (a shader binary keyed by hash, a parsed-asset cache blob)
// rather than a named content resource with a stable identity. These
// don't fit the res:// manifest model (their path IS the computed
// identity), but should still funnel through FileSystem for centralized
// logging/auditing rather than calling fopen() directly. Every call is
// logged with the exact path and mode.
FILE* openRawForRead(const char* devicePath);
// (Cache writes use io/AtomicFile.h: temp file + rename. There is deliberately no truncating "open for write" here.)

} // namespace FileSystem
