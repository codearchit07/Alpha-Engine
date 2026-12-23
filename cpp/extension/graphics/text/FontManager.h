// extension/graphics/text/FontManager.h — CPU-side font, glyph and text management (Stage 6). Header-only, like UiRecorder/NullBackend.
// Depends on shared/graphics, the UI ports and the C++ standard library ONLY: no GL, EGL, Android, JNI, FreeType, engine header or global state.
//
// Ownership / lifetime
//  * One FontManager per graphics instance (it talks to that instance's IGraphicsService). Fonts are addressed by FontHandle, minted from a
//    per-manager HandleTable bound to the instance id: a stale handle, a handle of another instance and the null handle are all rejected.
//  * A font OWNS its IGlyphSource (handed over at createFont), its glyph cache and its CPU atlas pages. Atlas pages are uploaded as R8
//    textures through IGraphicsService::createTexture with RecreateKind::Retained (the extension keeps the pixels; context loss is recovered
//    by the extension without re-rasterizing). The manager owns those TextureHandles and destroys them when the font is destroyed.
//  * A page texture is IMMUTABLE once created (the service has no texture-update call). Glyphs packed later make the page "dirty": a new
//    texture VERSION is created from a snapshot; glyphs are drawn only once the version that contains them is Ready. The superseded version
//    is RETIRED, not destroyed: quads already recorded in the current frame may still name it. Retired textures are destroyed once a newer
//    frame has begun (or immediately when the font is destroyed / the manager is destroyed).
//  * Nothing here retains pointers into recorder segment storage: layout results are handed to the emitter synchronously and never kept.
//
// Text semantics (legacy Font::drawText is the reference; differences are documented in cpp/docs/GraphicsText_6.md)
//  * One line, pen starts at (x, baselineY); glyph quad = (pen + bearingX, baselineY - bearingY, w, h); pen += advance26_6 >> 6 (integer pixels).
//  * Code points are decoded from UTF-8 (strict). No kerning, no shaping, no bidi, no combining/ligature handling, no line breaks ('\n' is a
//    control character and counts as a missing glyph, as in the legacy code).
//  * Missing glyph (code point < 32, no glyph in the source, unpackable, atlas full): policy per font - LegacySpace (default: no quad, pen += 0.3 * pixelSize),
//    Skip (no quad, no advance) or Replacement (draw the replacement code point's glyph, else LegacySpace).
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>
#include "shared/graphics/GfxHandle.h"
#include "shared/graphics/GfxTypes.h"
#include "shared/graphics/IGraphicsService.h"
#include "extension/graphics/text/GlyphSource.h"
#include "extension/graphics/text/Utf8.h"
#include "extension/graphics/ui/UiRecorderPorts.h"

namespace gfx {

enum class MissingGlyphPolicy : uint8_t { LegacySpace, Skip, Replacement };
enum class FontFail : uint8_t { None, NullSource, BadPixelSize, BadMetrics, BadAtlasSize, BadRange, SourceFailed, NoCapacity, UploadFailed, InstanceClosed };

struct FontDesc {
    int pixelSize = 0;                       // 1..1024; also the basis of the missing-glyph advance (0.3 * pixelSize)
    uint32_t atlasWidth = 0, atlasHeight = 0;   // 0 = Caps.maxAtlasSize (512 when the caps report none) and width / 2 (legacy 512x256)
    uint32_t maxPages = 4;                   // atlas pages this font may use (1..16); there is no eviction (see docs)
    uint32_t prewarmFirst = 32, prewarmLast = 127;   // glyphs rasterized and uploaded at creation (legacy: printable ASCII); first > last = none
    MissingGlyphPolicy missing = MissingGlyphPolicy::LegacySpace;
    uint32_t replacementCodepoint = '?';     // Replacement policy only
};

struct FontManagerConfig {
    uint32_t maxFonts = 256;
    uint32_t maxCachedGlyphsPerFont = 65536;   // bounds the cache (including cached "absent" answers) against hostile text
    uint32_t maxTextBytes = 1u << 20;          // longer strings are truncated and counted
};

struct FontResult { FontHandle handle; FontFail reason = FontFail::None; };

struct GlyphInfo {   // what lookupGlyph reports
    bool present = false;
    uint32_t page = 0;
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    int width = 0, height = 0, bearingX = 0, bearingY = 0;
    int advance = 0;        // pixels (legacy: advance26_6 >> 6)
    bool drawable = false;  // its page version is Ready right now
};

struct FontStats {
    uint32_t fontsCreated = 0, fontsDestroyed = 0, createRejected = 0;
    uint32_t glyphHits = 0, glyphMisses = 0;          // cache lookups that found / did not find a cached answer
    uint32_t glyphsPacked = 0, glyphsAbsent = 0;      // absent = source reported no glyph
    uint32_t glyphsBad = 0, atlasFull = 0, cacheFull = 0;
    uint32_t pagesCreated = 0, uploadsRequested = 0, uploadsFailed = 0, texturesRetired = 0, texturesDestroyed = 0;
    uint32_t textCalls = 0, glyphQuads = 0, missingGlyphs = 0, notReadyGlyphs = 0, invalidUtf8 = 0, truncatedTexts = 0, emptyTexts = 0;
    uint32_t badFontHandles = 0, crossInstanceFonts = 0;
};

class FontManager final : public IUiTextProvider {
public:
    FontManager(IGraphicsService& svc, const FontManagerConfig& cfg = FontManagerConfig())
        : svc_(svc), cfg_(clampCfg(cfg)), fonts_(svc.instanceId(), kMaxGenerationFonts, cfg_.maxFonts) {}
    ~FontManager() { destroyAll(); }
    FontManager(const FontManager&) = delete;
    FontManager& operator=(const FontManager&) = delete;

    // ------------------------------------------------------------------------------------------ fonts
    FontResult createFont(std::unique_ptr<IGlyphSource> src, const FontDesc& d) {
        FontResult res;
        const Caps caps = svc_.caps();
        if (!src) return reject(res, FontFail::NullSource);
        if (d.pixelSize < 1 || d.pixelSize > 1024) return reject(res, FontFail::BadPixelSize);
        const uint32_t aw = d.atlasWidth ? d.atlasWidth : (caps.maxAtlasSize > 0 ? uint32_t(caps.maxAtlasSize) : 512u);
        const uint32_t ah = d.atlasHeight ? d.atlasHeight : aw / 2;
        const uint32_t lim = caps.maxTextureSize > 0 ? uint32_t(caps.maxTextureSize) : 8192u;
        if (aw < 16 || ah < 16 || aw > lim || ah > lim || aw > 8192 || ah > 8192) return reject(res, FontFail::BadAtlasSize);
        if (d.maxPages < 1 || d.maxPages > 16) return reject(res, FontFail::BadRange);
        if (d.prewarmLast > 0x10FFFFu) return reject(res, FontFail::BadRange);
        FontRec rec;
        if (!src->metrics(rec.metrics)) return reject(res, FontFail::SourceFailed);
        const FontMetrics& m = rec.metrics;
        if (!(finiteBits(&m.ascender) && finiteBits(&m.descender) && finiteBits(&m.leading) && finiteBits(&m.capHeight)) ||
            m.ascender < 0 || m.descender < 0 || m.leading < 0 || m.capHeight < 0) return reject(res, FontFail::BadMetrics);
        rec.metrics.pixelSize = d.pixelSize;
        rec.src = std::move(src);
        rec.desc = d; rec.aw = aw; rec.ah = ah;
        rec.missingAdvance = 0.3f * float(d.pixelSize);
        if (d.prewarmFirst <= d.prewarmLast) {
            const uint32_t last = d.prewarmLast < d.prewarmFirst + 0x10000u ? d.prewarmLast : d.prewarmFirst + 0xFFFFu;   // bounded work
            for (uint32_t cp = d.prewarmFirst; cp <= last; ++cp) ensure(rec, cp);
        }
        flushPages(rec);
        for (AtlasPage& p : rec.pages) if (p.seq > 0 && !p.pending.valid() && !p.ready.valid()) { destroyRec(rec); return reject(res, FontFail::UploadFailed); }
        FontHandle h = fonts_.allocate(std::move(rec));
        if (!h.valid()) { destroyRec(rec); return reject(res, FontFail::NoCapacity); }   // rec was moved only on success
        ++st_.fontsCreated;
        res.handle = h;
        return res;
    }

    // Destroys the font and every texture it owns (live, pending and retired). Recording that still names the font's textures in the
    // current UI session loses those glyphs at seal (counted by the recorder as unresolved): destroy fonts between frames.
    bool destroyFont(FontHandle h) {
        if (!checkHandle(h)) return false;
        FontRec rec;
        fonts_.release(h, &rec);
        destroyRec(rec);
        ++st_.fontsDestroyed;
        return true;
    }

    bool fontMetrics(FontHandle h, FontMetrics& out) const {
        const FontRec* r = fonts_.get(h);
        if (!r) return false;
        out = r->metrics; return true;
    }
    size_t fontCount() const { return fonts_.liveCount(); }
    bool fontValid(FontHandle h) const { return fonts_.check(h) == HandleCheck::Ok; }

    // ------------------------------------------------------------------------------------------ glyphs
    // Looks the glyph up (rasterizing and packing it on first use). Returns false for an invalid font handle. `present == false` is a
    // legitimate answer (the font has no such glyph, or it cannot be stored).
    bool lookupGlyph(FontHandle h, uint32_t cp, GlyphInfo& out) {
        if (!checkHandle(h)) return false;
        FontRec& f = *fonts_.get(h);
        refresh(f);
        const GlyphEntry* e = ensure(f, cp);
        flushPages(f);
        out = GlyphInfo();
        if (e && e->present) fill(f, *e, out);
        return true;
    }

    // Rasterizes and uploads the glyphs of `utf8` now, so they can be drawn as soon as their page version is Ready (call before a frame).
    // Returns the number of distinct non-control glyphs that are now cached as present; -1 for an invalid font handle.
    int prepareGlyphs(FontHandle h, const char* utf8) {
        if (!checkHandle(h)) return -1;
        if (!utf8) return 0;
        FontRec& f = *fonts_.get(h);
        refresh(f);
        const char* end = scanEnd(utf8);
        int n = 0;
        for (const char* p = utf8; p < end;) {
            const Utf8Result r = utf8Next(p, end);
            if (r.cp < 32) continue;
            const GlyphEntry* e = ensure(f, r.cp);
            if (e && e->present) ++n;
        }
        flushPages(f);
        return n;
    }

    // Width the text occupies on one line = the pen advance layoutText would produce. false for an invalid font handle.
    bool measure(FontHandle h, const char* utf8, float& width) {
        width = 0;
        if (!checkHandle(h)) return false;
        if (!utf8) return true;
        FontRec& f = *fonts_.get(h);
        const char* end = scanEnd(utf8);
        float pen = 0;
        for (const char* p = utf8; p < end;) {
            const Utf8Result r = utf8Next(p, end);
            if (!r.valid) ++st_.invalidUtf8;
            const GlyphEntry* e = resolve(f, r.cp);
            pen += e ? float(e->advance) : (f.desc.missing == MissingGlyphPolicy::Skip ? 0.f : f.missingAdvance);
        }
        flushPages(f);
        width = pen; return true;
    }

    // Destroys retired texture versions that no frame in flight can still name (a newer frame has begun). Called automatically by layoutText.
    uint32_t collectRetired() {
        uint32_t n = 0;
        const uint32_t fr = svc_.frameInfo().frameIndex;
        fonts_.forEach([&](FontHandle, FontRec& f) { n += collect(f, fr, false); });
        return n;
    }

    // ------------------------------------------------------------------------------------------ IUiTextProvider
    UiTextReport layoutText(FontHandle h, const char* utf8, float x, float y, IUiGlyphEmitter& out) override {
        UiTextReport rep;
        if (!checkHandle(h)) { rep.status = UiTextStatus::BadFont; return rep; }
        if (!utf8) { rep.status = UiTextStatus::BadText; return rep; }
        FontRec& f = *fonts_.get(h);
        ++st_.textCalls;
        if (!utf8[0]) { rep.empty = true; ++st_.emptyTexts; return rep; }
        collectRetired();
        refresh(f);
        const char* end = scanEnd(utf8);
        if (*end) { rep.truncated = true; ++st_.truncatedTexts; }
        float pen = x;
        for (const char* p = utf8; p < end;) {
            const Utf8Result r = utf8Next(p, end);
            if (!r.valid) ++st_.invalidUtf8;
            bool notReady = false;
            const GlyphEntry* e = resolve(f, r.cp);
            if (!e) {   // missing glyph: policy
                ++rep.missing; ++st_.missingGlyphs;
                if (f.desc.missing != MissingGlyphPolicy::Skip) pen += f.missingAdvance;
                continue;
            }
            if (e->width > 0 && e->height > 0) {
                const AtlasPage& pg = f.pages[e->page];
                if (pg.ready.valid() && e->seq <= pg.readySeq) {
                    UiGlyphQuad q;
                    q.x = pen + float(e->bearingX); q.y = y - float(e->bearingY); q.w = float(e->width); q.h = float(e->height);
                    q.u0 = e->u0; q.v0 = e->v0; q.u1 = e->u1; q.v1 = e->v1; q.texture = pg.ready;
                    out.glyph(q); ++rep.glyphs; ++st_.glyphQuads;
                } else notReady = true;
            }
            if (notReady) { ++rep.notReady; ++st_.notReadyGlyphs; }
            pen += float(e->advance);
        }
        flushPages(f);
        return rep;
    }

    const FontStats& stats() const { return st_; }
    const FontManagerConfig& config() const { return cfg_; }
    // Test/diagnostic view of one font (false for an invalid handle).
    bool fontDiagnostics(FontHandle h, uint32_t& pages, uint32_t& cachedGlyphs, uint32_t& retired) const {
        const FontRec* f = fonts_.get(h);
        if (!f) return false;
        pages = uint32_t(f->pages.size()); cachedGlyphs = uint32_t(f->glyphs.size()); retired = uint32_t(f->retired.size()); return true;
    }
    bool pageTexture(FontHandle h, uint32_t page, TextureHandle& ready, TextureHandle& pending) const {
        const FontRec* f = fonts_.get(h);
        if (!f || page >= f->pages.size()) return false;
        ready = f->pages[page].ready; pending = f->pages[page].pending; return true;
    }

private:
    static constexpr uint32_t kMaxGenerationFonts = 0xFFFFFu;
    struct GlyphEntry {
        bool present = false;
        uint32_t page = 0, seq = 0;       // seq: the page's pack counter when this glyph was written; drawable once readySeq >= seq
        float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
        int width = 0, height = 0, bearingX = 0, bearingY = 0, advance = 0;
    };
    struct AtlasPage {
        uint32_t w = 0, h = 0;
        std::vector<uint8_t> px;
        int curX = 0, curY = 0, rowH = 0;
        uint32_t seq = 0;                           // glyphs packed so far
        TextureHandle ready, pending;
        uint32_t readySeq = 0, pendingSeq = 0;      // value of `seq` captured in the snapshot of each version
    };
    struct Retired { TextureHandle tex; uint32_t frame = 0; };
    struct FontRec {
        std::unique_ptr<IGlyphSource> src;
        FontMetrics metrics; FontDesc desc;
        uint32_t aw = 0, ah = 0; float missingAdvance = 0;
        std::vector<AtlasPage> pages;
        std::unordered_map<uint32_t, GlyphEntry> glyphs;
        std::vector<Retired> retired;
    };
    struct EndGuard { IGlyphSource& s; ~EndGuard() { s.endRasterize(); } };

    // Bit test on the stored object. Not the library helpers, and NOT a by-value float parameter either: buildA7.sh compiles with -ffast-math and
    // recent Clang then marks float parameters/returns as never NaN/inf, so a value-passed NaN is already "poison" and the test is folded away.
    static bool finiteBits(const float* f) { uint32_t b; static_assert(sizeof(b) == sizeof(float), "float is 32-bit"); std::memcpy(&b, f, sizeof b); return (b & 0x7F800000u) != 0x7F800000u; }
    static FontManagerConfig clampCfg(FontManagerConfig c) {
        if (c.maxFonts < 1) c.maxFonts = 1;
        if (c.maxFonts > 0xFFFFFu) c.maxFonts = 0xFFFFFu;
        if (c.maxCachedGlyphsPerFont < 1) c.maxCachedGlyphsPerFont = 1;
        if (c.maxTextBytes < 1) c.maxTextBytes = 1;
        return c;
    }
    FontResult reject(FontResult& r, FontFail why) { r.handle = FontHandle(); r.reason = why; ++st_.createRejected; return r; }

    bool checkHandle(FontHandle h) {
        const HandleCheck c = fonts_.check(h);
        if (c == HandleCheck::Ok) return true;
        if (c == HandleCheck::WrongInstance) ++st_.crossInstanceFonts; else ++st_.badFontHandles;
        return false;
    }
    const char* scanEnd(const char* s) const {
        const char* p = s; const char* lim = s + cfg_.maxTextBytes;
        while (p < lim && *p) ++p;
        return p;
    }

    // Glyph entry that can be DRAWN/advanced for `cp` under the font's missing-glyph policy; nullptr = treat as missing.
    const GlyphEntry* resolve(FontRec& f, uint32_t cp) {
        const GlyphEntry* e = cp < 32 ? nullptr : ensure(f, cp);
        if (e && e->present) return e;
        if (f.desc.missing == MissingGlyphPolicy::Replacement && cp != f.desc.replacementCodepoint && f.desc.replacementCodepoint >= 32) {
            const GlyphEntry* r = ensure(f, f.desc.replacementCodepoint);
            if (r && r->present) return r;
        }
        return nullptr;
    }

    // Returns the cached entry (present or absent), creating it on first use. nullptr only when the cache is full and the answer was not stored.
    const GlyphEntry* ensure(FontRec& f, uint32_t cp) {
        auto it = f.glyphs.find(cp);
        if (it != f.glyphs.end()) { ++st_.glyphHits; return &it->second; }
        ++st_.glyphMisses;
        if (f.glyphs.size() >= cfg_.maxCachedGlyphsPerFont) { ++st_.cacheFull; return nullptr; }
        GlyphEntry e;
        GlyphBitmap bm;
        if (f.src->rasterize(cp, bm)) {
            EndGuard g{*f.src};
            const bool geomOk = bm.width >= 0 && bm.height >= 0 && bm.width <= 65535 && bm.height <= 65535 && std::abs(bm.bearingX) < 65536 && std::abs(bm.bearingY) < 65536;
            const bool emptyBmp = bm.width == 0 || bm.height == 0;
            const bool dataOk = emptyBmp || (bm.data && bm.pitch >= bm.width);
            if (!geomOk || !dataOk) { ++st_.glyphsBad; }
            else {
                int adv = bm.advance26_6 < 0 ? 0 : (bm.advance26_6 > (1 << 24) ? (1 << 24) : bm.advance26_6);
                e.advance = adv >> 6;                       // legacy truncation
                e.bearingX = bm.bearingX; e.bearingY = bm.bearingY;
                if (emptyBmp) { e.present = true; e.width = 0; e.height = 0; e.page = 0; ++st_.glyphsPacked; }   // e.g. space: advance only, no atlas space
                else if (pack(f, bm, e)) { e.present = true; ++st_.glyphsPacked; }
                else ++st_.atlasFull;
            }
        } else ++st_.glyphsAbsent;
        return &(f.glyphs[cp] = e);
    }

    bool pack(FontRec& f, const GlyphBitmap& bm, GlyphEntry& e) {
        const int pad = 2, bw = bm.width, bh = bm.height;
        if (uint32_t(bw) + pad >= f.aw || uint32_t(bh) + pad >= f.ah) return false;   // can never fit, not even in an empty page
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (f.pages.empty() || attempt == 1) {
                if (f.pages.size() >= f.desc.maxPages) return false;
                AtlasPage np; np.w = f.aw; np.h = f.ah; np.px.assign(size_t(f.aw) * f.ah, 0);
                f.pages.push_back(std::move(np)); ++st_.pagesCreated;
            }
            AtlasPage& p = f.pages.back();
            int cx = p.curX, cy = p.curY, rh = p.rowH;
            if (cx + bw + pad >= int(p.w)) { cx = 0; cy += rh + pad; rh = 0; }    // legacy packer rules
            if (cy + bh + pad >= int(p.h)) continue;                               // page full: try a fresh one
            for (int row = 0; row < bh; ++row) std::memcpy(&p.px[size_t(cy + row) * p.w + cx], bm.data + size_t(row) * bm.pitch, size_t(bw));
            e.page = uint32_t(f.pages.size() - 1); e.seq = ++p.seq;
            e.u0 = float(cx) / float(p.w); e.v0 = float(cy) / float(p.h); e.u1 = float(cx + bw) / float(p.w); e.v1 = float(cy + bh) / float(p.h);
            e.width = bw; e.height = bh;
            p.curX = cx + bw + pad; p.curY = cy; p.rowH = bh > rh ? bh : rh;
            return true;
        }
        return false;
    }

    void fill(const FontRec& f, const GlyphEntry& e, GlyphInfo& o) const {
        o.present = true; o.page = e.page; o.u0 = e.u0; o.v0 = e.v0; o.u1 = e.u1; o.v1 = e.v1;
        o.width = e.width; o.height = e.height; o.bearingX = e.bearingX; o.bearingY = e.bearingY; o.advance = e.advance;
        o.drawable = (e.width == 0 || e.height == 0) ? true : (e.page < f.pages.size() && f.pages[e.page].ready.valid() && e.seq <= f.pages[e.page].readySeq);
    }

    // Promotes a Ready pending version, drops a Failed one. Cheap when nothing is pending (no service call).
    void refresh(FontRec& f) {
        for (AtlasPage& p : f.pages) {
            if (!p.pending.valid()) continue;
            ResourceState s;
            if (!svc_.textureState(p.pending, s)) { p.pending = TextureHandle(); ++st_.uploadsFailed; continue; }   // handle no longer valid
            if (s == ResourceState::Ready) {
                if (p.ready.valid()) retire(f, p.ready);
                p.ready = p.pending; p.readySeq = p.pendingSeq; p.pending = TextureHandle();
            } else if (s == ResourceState::Failed) { svc_.destroyTexture(p.pending); p.pending = TextureHandle(); ++st_.uploadsFailed; }
        }
    }

    // Requests a new texture version for every page that has glyphs newer than its latest version (one pending version per page).
    void flushPages(FontRec& f) {
        for (AtlasPage& p : f.pages) {
            if (p.pending.valid()) continue;
            const uint32_t have = p.ready.valid() ? p.readySeq : 0;
            if (p.seq == 0 || p.seq <= have) continue;
            TextureDesc d; d.width = p.w; d.height = p.h; d.format = PixelFormat::R8; d.linearFilter = true; d.mipmaps = false;
            d.policy = RecreatePolicy::retained();
            PixelBlock blk; blk.data = p.px.data(); blk.width = p.w; blk.height = p.h; blk.format = PixelFormat::R8;
            ++st_.uploadsRequested;
            const TextureResult tr = svc_.createTexture(d, &blk);
            if (!tr.handle.valid()) { ++st_.uploadsFailed; continue; }
            p.pending = tr.handle; p.pendingSeq = p.seq;
        }
    }

    void retire(FontRec& f, TextureHandle t) { f.retired.push_back({t, svc_.frameInfo().frameIndex}); ++st_.texturesRetired; }
    uint32_t collect(FontRec& f, uint32_t frameNow, bool all) {
        uint32_t n = 0;
        for (size_t i = 0; i < f.retired.size();) {
            if (all || f.retired[i].frame < frameNow) { svc_.destroyTexture(f.retired[i].tex); ++st_.texturesDestroyed; ++n; f.retired.erase(f.retired.begin() + long(i)); }
            else ++i;
        }
        return n;
    }
    void destroyRec(FontRec& f) {
        for (AtlasPage& p : f.pages) {
            if (p.ready.valid())   { svc_.destroyTexture(p.ready);   ++st_.texturesDestroyed; p.ready = TextureHandle(); }
            if (p.pending.valid()) { svc_.destroyTexture(p.pending); ++st_.texturesDestroyed; p.pending = TextureHandle(); }
        }
        collect(f, 0, true);
    }
    void destroyAll() {
        std::vector<FontHandle> hs;
        fonts_.forEach([&](FontHandle h, FontRec&) { hs.push_back(h); });
        for (FontHandle h : hs) destroyFont(h);
    }

    IGraphicsService& svc_;
    FontManagerConfig cfg_;
    HandleTable<FontTag, FontRec> fonts_;
    FontStats st_;
};

}  // namespace gfx
