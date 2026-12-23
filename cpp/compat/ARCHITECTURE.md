# GPU Compatibility & Safety Framework — Architecture Document
## For: AlphaEngine (Android Native C++ / OpenGL ES)

---

## Overview

This framework transforms the engine from a "crash on bad GPU" state into a
commercial-grade compatibility layer that survives hostile Android environments
without ever hard-crashing the process.

It mirrors the pattern used by Free Fire, PUBG Mobile, Unity's mobile RHI
fallback, and Unreal Engine's Android compatibility layer.

---

## Module Map

```
engine/compat/
├── GPUCompat.h/.cpp        — Master capability probe & tier selector
├── EGLSafety.h/.cpp        — EGL context creation with fallback chain
├── GLGuard.h/.cpp          — Null-safe GL resource validation wrappers
├── SafeShaderCache.h/.cpp  — Shader binary cache with source fallback
├── RenderWatchdog.h/.cpp   — Frame hang + GPU timeout detection
├── CompatRenderer.h/.cpp   — Integration glue (wires all modules together)
├── CompatPatch.java        — Java-side failure dialog bridge
├── INTEGRATION_PATCH.cpp   — Exact diff to apply to existing engine files
└── CMakeLists_compat.txt   — Build system additions
```

---

## Initialization Order (Crash-Safe)

```
JNI: Java_..._init()
  │
  ├─ 1. MemoryManager_init()          [no GL dependency — always safe]
  │
  ├─ 2. CompatRenderer::boot()
  │     │
  │     ├─ GPUCompat::init()
  │     │   ├─ detectDriver()         [glGetString with null guard]
  │     │   │   ├─ Vendor / renderer / version parse
  │     │   │   ├─ Emulator detection (12 platforms)
  │     │   │   └─ Driver blacklist application
  │     │   │
  │     │   ├─ probeCapabilities()    [runtime tests, never trust glGetString]
  │     │   │   ├─ probeVBO()
  │     │   │   ├─ probeVAO()         [OES + GLES3 fallback]
  │     │   │   ├─ probeFBO()
  │     │   │   ├─ probeFBODepthTexture()
  │     │   │   ├─ probeMRT()
  │     │   │   ├─ probeFloatTexture()
  │     │   │   ├─ probeHalfFloatTexture()
  │     │   │   ├─ probeShaderBinary() [REAL binary round-trip test]
  │     │   │   ├─ probeInstancing()
  │     │   │   ├─ probeETC2()
  │     │   │   └─ estimateVRAMMB()
  │     │   │
  │     │   ├─ selectTier()           [TIER_0 / TIER_1 / TIER_2 / FATAL]
  │     │   ├─ buildFeatureFlags()    [per-tier toggle map]
  │     │   └─ On FATAL → showFailureDialog() → return ok=false
  │     │
  │     ├─ SafeShaderCache::init()    [binary or source-compile mode]
  │     │
  │     ├─ RenderWatchdog::start()    [background thread, 500ms poll]
  │     │
  │     └─ logDiagnosticReport()      [full GPU report to logcat]
  │
  ├─ 3. Existing init (fonts, asset cache, etc.)
  │
  └─ 4. gAppState = RUNNING  [only if boot.ok == true]
```

---

## Renderer Tiers

| Tier | Condition | Features |
|------|-----------|----------|
| TIER_FATAL | Null driver, broken VBO, broken FBO, crash risk | Show dialog, stop |
| TIER_0 | GLES2-only, emulator, low VRAM (<64MB) | No shadows, no postprocess, no HDR, no shader cache, 512px atlas |
| TIER_1 | GLES3 but broken shadows/MRT/float | Shadows if safe, no postprocess, no HDR, 1024px atlas |
| TIER_2 | Full GLES3, all probes pass | All features, 2048px atlas |

---

## Driver Blacklist

Vendors / renderers with known bugs get flags set automatically:

| GPU / Platform | Flags |
|----------------|-------|
| Mali T6xx/T7xx/T8xx | `brokenMRT`, `brokenDepthTexture` |
| Mali-400 / Mali-450 | `brokenVAO`, `brokenInstancedDraw` |
| Adreno 2xx | `brokenShaderBinary` |
| PowerVR SGX / Series5 | `brokenFloatTex` |
| SwiftShader | `brokenShaderBinary`, `brokenInstancedDraw`, `brokenMRT` |
| VirtualBox | same as SwiftShader + `isEmulator` |
| Mesa | same as SwiftShader |
| BlueStacks | `brokenFBOAttach`, `brokenShaderBinary` |
| VPhoneGaga / VMOS | `gpuCrashRisk` → forces TIER_0 |
| ANGLE | `isAngle` (no other flags — ANGLE is generally stable) |

---

## Emulator Detection

Detected by cross-referencing GL_VENDOR, GL_RENDERER, and GL_VERSION
(emulators typically spoof one but not all three):

- VPhoneGaga, VMOS, BlueStacks, LDPlayer, Nox, MuMu
- Android Studio Emulator (ranchu / generic renderer)
- Genymotion
- SwiftShader (Google's software renderer)
- VirtualBox GLES
- Mesa (LLVMpipe / softpipe)
- ANGLE (Chrome's GL-to-Vulkan/D3D translation layer)

---

## Capability Probes — What They Actually Test

Every probe creates a real GL object, uses it, verifies the result, and
destroys it. It does NOT rely on `glGetString(GL_EXTENSIONS)` alone because:

- Some drivers claim extensions they don't implement
- Some drivers implement extensions incorrectly
- Some emulators lie about every extension string

### Shader Binary Probe (most important)
The binary probe performs a full round-trip:
1. Compile a trivial GLSL program
2. Call `glGetProgramBinaryOES` to retrieve the blob
3. Verify `got > 0` bytes and no GL error
4. Only marks `shaderBinary = true` if ALL three steps succeed

This catches the common pattern of drivers that claim `GL_OES_get_program_binary`
but return 0 bytes from `glGetProgramBinaryOES`.

---

## Failure Dialog

When the environment is unrecoverable:

```
┌──────────────────────────────────────────┐
│          Device Not Supported            │
│                                          │
│  This Environment Doesn't Support:       │
│  Broken Framebuffer Driver               │
│                                          │
│  [                Exit                 ] │
└──────────────────────────────────────────┘
```

- Posted to UI thread from any JNI thread via `Handler(Looper.getMainLooper())`
- Non-dismissible (`setCancelable(false)`)
- Calls `finishAndRemoveTask()` + `System.exit(0)` on Exit
- C++ side never crashes — returns `ok=false` from `boot()`, engine stops

### Failure Codes

| Code | Shown As |
|------|----------|
| INVALID_GPU_DRIVER | Invalid GPU Driver |
| BROKEN_EGL_CONTEXT | Broken EGL Context |
| GLES3_REQUIRED | OpenGL ES 3 Required |
| GPU_MEMORY_TOO_LOW | GPU Memory Too Low |
| BROKEN_FRAMEBUFFER_DRIVER | Broken Framebuffer Driver |
| SHADER_BINARY_PIPELINE_UNSUPPORTED | Shader Binary Pipeline Unsupported |
| UNSUPPORTED_TEXTURE_FORMAT | Unsupported Texture Format |
| EMULATOR_GPU_CRASH_RISK | Emulator GPU Crash Risk |
| DRIVER_RETURNED_INVALID_GL_OBJECT | Driver Returned Invalid GL Object |
| SHADER_COMPILER_FAILED | Shader Compiler Failed |
| UNSTABLE_EXTENSION_IMPLEMENTATION | Unstable Extension Implementation |
| BROKEN_VBO_DRIVER | Broken VBO Driver |
| NULL_GL_FUNCTIONS | Null-Returning GL Driver |

---

## GLGuard — Null Safety Rules

Every GL resource creation in the engine must go through GLGuard:

| Old pattern | New pattern |
|-------------|-------------|
| `glGenTextures(1, &id)` | `id = GL_GUARD_TEX("name")` |
| `glGenFramebuffers(1, &fbo)` | `fbo = GL_GUARD_FBO("name")` |
| `glGenRenderbuffers(1, &rbo)` | `rbo = GL_GUARD_RBO("name")` |
| `glGenBuffers(1, &vbo)` | `vbo = GL_GUARD_BUF("name")` |
| `glCreateShader(type)` + compile | `GL_GUARD_VERT(src, "name")` |
| `glCreateProgram()` + link | `GL_GUARD_PROG(vs, fs, "name")` |
| `glGetError()` check | `GL_GUARD_CHECK()` |

All macros embed `__FILE__` and `__LINE__` in the debug label for instant crash-site identification in logcat.

---

## RenderWatchdog

Background thread polls every 500ms. Detects:

| Condition | Threshold | Action |
|-----------|-----------|--------|
| Frame stall | 5000ms with no `frameEnd()` | Fire `onHang` callback |
| GL error spike | 15 consecutive errors | Fire `onHang` callback |

The `onHang` callback sets `s_hangRecovery = true`. The next `frameBegin()` 
returns `false` (skip frame), which gives the GL driver time to recover.
After one skipped frame, rendering resumes normally. If hangs persist,
the engine can escalate to full context reset.

---

## SafeShaderCache — Fallback Chain

```
getProgram(vs, fs)
  │
  ├─ 1. In-memory table hit → return immediately
  │
  ├─ 2. Disk binary hit → loadBinary() → link → validate
  │       ├─ success → store in memory, return
  │       └─ fail (driver changed) → delete .bin, fall through
  │
  ├─ 3. Source compile (attempt 1)
  │       ├─ success → save binary to disk, store in memory, return
  │       └─ fail → retry once
  │
  ├─ 4. Source compile (attempt 2 / retry)
  │       ├─ success → save binary, return
  │       └─ fail → detect if compiler is broken
  │
  └─ 5. Broken compiler → compile kFallbackVS + kFallbackFS
          (trivial MVP + solid color — always works)
```

---

## EGL Fallback Chain

```
createContext(preferGLES3=true, preferMSAA=true)
  ├─ Attempt: GLES3 + MSAA4 + D24 + RGB888
  ├─ Attempt: GLES3 + D24 + RGB888
  ├─ Attempt: GLES3 + D16 + RGB888
  ├─ Attempt: GLES3 + D16 + RGB565
  ├─ Attempt: GLES2 + D16 + RGB888
  └─ Attempt: GLES2 + D16 + RGB565
              └─ All fail → return ok=false → showFailureDialog
```

---

## Thread Safety

| Component | Thread-safety |
|-----------|---------------|
| GPUCompat state | Init-once, read-only after boot — safe from any thread |
| CompatRenderer::isEnabled() | Atomic reads — safe from render + game threads |
| RenderWatchdog | Internal mutex + atomic — safe from any thread |
| GLGuard | Must be called from GL thread only (GL is not thread-safe) |
| SafeShaderCache | Must be called from GL thread only |
| showFailureDialog | Posts to main thread via Handler — safe from GL thread |

---

## Adding a New Feature Gate

To add a new capability (e.g. "compute shaders"):

1. Add a probe function in `GPUCompat.cpp`:
   ```cpp
   static bool probeComputeShaders(const DriverProfile& d) {
       if (d.glesMajorVersion < 3) return false;
       GLint maxGroups = 0;
       glGetIntegerv(GL_MAX_COMPUTE_WORK_GROUP_COUNT, &maxGroups);
       return (maxGroups > 0) && glNoError("probeCompute");
   }
   ```

2. Add a field to `Caps`:
   ```cpp
   bool computeShaders = false;
   ```

3. Call the probe in `probeCapabilities()`:
   ```cpp
   c.computeShaders = probeComputeShaders(d);
   ```

4. Add to `FeatureFlags` and set in `buildFeatureFlags()` per tier.

5. Query via `CompatRenderer::isEnabled("computeshaders")` in engine code.

---

## Production Checklist

- [ ] `GLGuard` macros used for ALL glGen*/glCreate* calls
- [ ] Shadow FBO creation gated on `isEnabled("shadows")`
- [ ] Postprocess FBO gated on `isEnabled("postprocess")`
- [ ] Atlas size reads `getMaxAtlasSize()` not a hardcoded constant
- [ ] `Java_..._reinit` calls `CompatRenderer::reboot()` not raw `initRenderer()`
- [ ] `Java_..._render` wraps frame with `frameBegin()` / `frameEnd()`
- [ ] Activity has `showCompatibilityError(String)` instance method
- [ ] `CompatRenderer::shutdown()` called from `onDestroy`
- [ ] CMakeLists links `GLESv3`, `EGL`, `Threads::Threads`
- [ ] NDK r21+ (for full GLES3 header support)
