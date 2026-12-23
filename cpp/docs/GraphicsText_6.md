# Stage 6 — Text, font and glyph management (CPU side)

Status: implemented; verified on GCC 13 / x86-64 only (see "Verification"). NOT verified: Clang, Android/NDK, ARM64 (to be run by the owner with `tools/validate_gfx_platform.sh`), real OpenGL rendering.

## 1. What was inspected first (nothing was assumed)
| Finding | Where |
|---|---|
| Legacy text = `Font::drawText` / `measureWidth` in `core/FontRenderer.*`: FreeType (`FT_Load_Char`, `FT_LOAD_RENDER`), a `std::map<unsigned char,GlyphInfo>`, one 8-bit atlas (ATLAS_W x ATLAS_W/2 = caps based, 512x256 by default) packed row by row with a 2 px gap, ASCII 32..127 pre-packed, upload as `GL_ALPHA`. Pen advance = `advance.x >> 6` (integer pixels); bytes < 32 or >= 128 advance `fontSize*0.3` with no quad; quads use `MODE_TEXT`, position `(pen+bearingX, y-bearingY)`. No kerning, no shaping, no line breaks. | `core/FontRenderer.cpp` |
| Legacy ownership: `FontCache` (process-wide singleton, `FONTS`), one `Font` per pixel size, a global `gFont`, GL texture owned by the `Font`. | `core/FontCache.h` |
| Font library: FreeType, included directly by legacy code (`ft2build.h`). It is NOT visible to `shared/graphics` or `extension/graphics` and stays that way. | `core/FontRenderer.h` |
| The graphics contracts already had `FontHandle` (Stage 1) and `IUiRecorder::text(font,text,x,y,rgba,layer)` but no way to create a font; `UiRecorder::text` rejected everything (`TextUnsupported`). Textures: `IGraphicsService::createTexture` supports `R8` and `RecreatePolicy::retained()`. | `shared/graphics`, `ui/UiRecorder.h` |
| `view/TextWrap.h` and the views do wrapping/alignment/scale on top of `drawText`; they are not part of the legacy glyph path and are not touched. | `view/` |

## 2. Architecture and dependency boundaries
```
host (outside the module)         extension/graphics/text            extension/graphics/ui           IGraphicsService / backend
 FreeType adapter  ---------->  IGlyphSource (port)                                                    createTexture(R8, Retained)
 (implements IGlyphSource)      FontManager : IUiTextProvider  <--- UiRecorder::text() ---> quadEx()   destroyTexture / textureState
                                 fonts, glyph cache, atlas pages,
                                 layout, texture versions
```
| Piece | Location | Role |
|---|---|---|
| `IGlyphSource`, `FontMetrics`, `GlyphBitmap` | `extension/graphics/text/GlyphSource.h` (new) | Port: the host supplies metrics and glyph bitmaps. The module never links a font library. |
| `Utf8.h` | `extension/graphics/text/` (new) | Strict UTF-8 decoder (no allocation, bounded by `end`). |
| `FontManager` | `extension/graphics/text/FontManager.h` (new, header-only) | Font table (per-manager `HandleTable<FontTag>` bound to the instance id), glyph cache, CPU atlas pages, layout, atlas texture versions. Implements `IUiTextProvider`. |
| `IUiTextProvider`, `IUiGlyphEmitter`, `UiGlyphQuad`, `UiTextReport` | `extension/graphics/ui/UiRecorderPorts.h` (additive) | Extension-internal port between the recorder and the text layer. |
| `UiRecorder::text` | `extension/graphics/ui/UiRecorder.h` (modified) | Validates, calls the provider, turns each glyph quad into a text-mode quad through the existing recording path (`quadCore`). |

Rules honoured: `shared/graphics` is unchanged (contracts only; not one byte). `IUiRecorder`, `IGraphicsService`, `IGfxBackend`, `UiSegment`, `core/Batch.*` unchanged (Batch byte-identical to the Stage 5 zip). Header-only: no new `.cpp` under `cpp/`, `buildA7.sh` compiles nothing new. No GL/EGL/Android/JNI/FreeType in the module (boundary checker B1-B6: 0 violations; object scan clean). No process-wide mutable state (the guard's UI probe now instantiates the whole text layer). One `FontManager` per graphics instance; the recorder holds the provider as a non-owning pointer.

No new shared contract was needed: the `FontHandle` type and `text()` signature already existed, and atlas pages go through the existing `createTexture`. The only additions are extension-internal.

## 3. Behaviour (each point is tested)
1. **Font creation** `createFont(unique_ptr<IGlyphSource>, FontDesc)`. Invalid: null source, pixel size outside 1..1024, atlas smaller than 16 or larger than 8192 / `Caps.maxTextureSize`, `maxPages` outside 1..16, prewarm range above U+10FFFF, source `metrics()` false, non-finite or negative metrics, handle table full, texture upload refused (budget, closed instance). Every failure returns the null handle plus a `FontFail` reason, counts `createRejected`, and leaves nothing behind (no texture, no table slot). Atlas size defaults come from `Caps.maxAtlasSize` at creation time (design item U-7), height = width / 2.
2. **Ownership**: the font owns its source, glyph cache, CPU pages and the texture handles it created. `destroyFont` and the manager destructor destroy every texture (live, pending, retired). A second destroy, a stale handle, a handle of another instance and the null handle are rejected (`badFontHandles` / `crossInstanceFonts`).
3. **Glyph lookup/caching**: first use rasterizes (`rasterize`/`endRasterize` always paired, bitmap copied into the page before `endRasterize`), later uses are cache hits. A glyph the source does not have is cached as absent (asked once). Cache size per font is bounded (`maxCachedGlyphsPerFont`, default 65,536; beyond it answers are not stored and `cacheFull` counts). Hostile bitmaps (negative size, pitch < width, null data, absurd bearing) are refused, never copied, counted (`glyphsBad`). Negative advances clamp to 0. The pre-warm range (default 32..127, as legacy) is rasterized at creation.
4. **Metrics/positioning** (legacy-compatible): pen starts at `(x, baselineY)`; quad = `(pen+bearingX, baselineY-bearingY, w, h)`; pen += `advance26_6 >> 6`. Empty bitmaps (space) take no atlas space. `measure()` returns exactly the pen advance `layoutText` produces. Packing keeps the legacy row/2 px rules.
5. **Atlas textures are immutable**; there is no texture-update call in the service. A page that gains glyphs gets a NEW texture version from a snapshot (R8, linear filter, `Retained` so the extension recreates it after context loss without re-rasterizing). A glyph is drawn only when the Ready version contains it (`seq <= readySeq`); otherwise it is not drawn and counted (`notReady`). The superseded version is retired, not destroyed, because quads recorded earlier in the same frame may still name it; it is destroyed once a newer frame has begun. Promotion of a Ready version is polled lazily on use (no service call when nothing is pending).
6. **Missing glyphs** (code point < 32, absent in the source, unpackable, atlas full): `LegacySpace` (default: no quad, pen += 0.3 x pixelSize, as legacy), `Skip` (no quad, no advance), `Replacement` (draw the replacement code point, default '?'; falls back to LegacySpace). Counted per call (`missing`) and in total.
7. **Text recording**: `UiRecorder::text` -> provider -> one text-mode quad per glyph (colour 0xRRGGBBAA on all corners, layer as given, `kUiModeText`). Everything downstream (sorting, merge by texture+layer, overflow segmentation, clip/blend state, resolution of the atlas handle at seal, pinning) is the unchanged Stage 5 code. Without a provider, `text()` is rejected as `TextUnsupported` exactly as in Stage 5.
8. **Rejected-command accounting**: new reasons `TextBadString` (null string) and `TextBadFont` (null/stale/foreign/destroyed font). Outside a session and re-entrant calls keep their Stage 5 reasons. An empty string is a no-op counted in `textEmpty` (not a rejection, like `tris(0)`). `rejectedCommands() == sum(rejected[])` still holds. New stats: `textCalls`, `textGlyphQuads`, `textMissingGlyphs`, `textNotReadyGlyphs`, `textEmpty`, `textTruncated`. The provider cannot call back into the recorder (`textBusy_` -> `Reentrant`).
9. **Limits**: strings longer than `maxTextBytes` (default 1 MiB) are truncated and counted.

## 4. Deliberate differences from the legacy `Font`
| Legacy | Stage 6 |
|---|---|
| bytes >= 128 each advance 0.3 x size | UTF-8 decoded; code points the source has are drawn; invalid bytes are one U+FFFD each |
| `measureWidth` ignores missing glyphs while `drawText` advances for them | `measure` == layout advance (consistent) |
| missing printable glyph: `continue`, no advance | treated as missing: advance per policy |
| space consumes 2 px in the atlas | empty bitmaps take no space (UVs of later glyphs shift; no visible change) |
| process-wide `FONTS` singleton, GL texture inside `Font` | per-instance manager, textures through the service |
| `GL_ALPHA` texture | `R8` (the backend decides the GL format in Stage 9) |
| glyphs drawable immediately on the GL thread | a texture version is drawable after the instance realized its creation (next frame boundary); first-use glyphs are skipped for that frame and counted. `prepareGlyphs()` before the frame avoids it |
| alignment/scale/clip inside callers | unchanged: callers compute x/y; `text()` keeps the `Font::drawText` parameters (design item U-13 for the full signature is NOT implemented: `IUiRecorder::text` has no alignment/scale/clip parameters and was not extended) |

## 5. Unicode and shaping limitations (explicit)
Code point lookup only. No shaping (Arabic, Indic, Thai joining), no bidirectional reordering, no kerning, no ligatures, no combining-mark placement, no grapheme clusters, no emoji sequences/colour glyphs, no font fallback chain, no line breaking ('\n' is a control character = missing glyph), no vertical text. A host that needs these must shape outside and pass positioned glyphs through `quadEx`, or Stage 6 must be extended. Glyph coverage is whatever the host's `IGlyphSource` provides.

## 6. Other limitations / not verified
- No eviction: when a font's `maxPages` are full, further new glyphs are "atlas full" (counted, treated as missing). Rebuilding/evicting is future work.
- Not thread-safe (one UI/GL thread, like the recorder). The legacy U-7 idea of rasterizing off the GL thread under a mutex is NOT implemented.
- Texture creation is realized at a frame boundary: a font created mid-frame draws from the next frame.
- A font destroyed while the current UI session still holds quads for its textures loses those glyphs at seal (counted by the recorder as unresolved).
- There is no FreeType adapter in the module. The host adapter (an `IGlyphSource` over `FT_Load_Char`) is not written or tested here; legacy `Font` is still the only code path that rasterizes with FreeType. Hence NOT verified: real glyph rendering, FreeType metric conversion, GL text appearance.
- Performance and memory not measured (a 512x256 page = 128 KiB CPU + 128 KiB retained by the extension per page version; a retired version is released one frame later).
- Under `-ffast-math` (buildA7.sh) library finiteness helpers can be folded away: the found defect is fixed by a bit-level test (the a7like/release matrix runs caught it).
- Sanitizers: x86-64 glibc only.

## 7. Verification (what was actually run; GCC 13, x86-64 Linux, 1 core)
See CHANGES.md for the numbers; the owner must run `sh tools/validate_gfx_platform.sh --out validation_out_termux` in Termux for Clang/ARM64 (the validator now builds and runs `test_stage6_text`).
