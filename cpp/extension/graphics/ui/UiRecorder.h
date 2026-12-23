// extension/graphics/ui/UiRecorder.h — CPU-side UI recorder (Stage 5). Implements IUiRecorder; never touches GL, a backend or the engine.
// Header-only, like NullBackend: it depends on shared/graphics and the C++ standard library only, and is compiled only where a host includes it.
//
// What it owns (the extension decides, the backend executes): command recording, layer sorting, adjacent-command merging, capacity /
// overflow handling and segmentation, clip/blend state transitions, texture-handle resolution, accounting of rejected commands.
//
// Semantics (the legacy core/Batch behaviour is the reference; every difference is listed in cpp/docs/GraphicsUiRecorder_5.md):
//  * Storage is per recorder (per graphics instance): kUiMaxSegmentVertices = 131,072 UiVertex; a quad needs 6, so 131,070 are usable.
//  * A command that does not fit seals the pending segment, submits it to the sink and continues in a fresh one; nothing is lost
//    and order across segments is the submission order.
//  * Inside one segment, draw commands are stably sorted by layer only (never by texture), per RUN: a clip/blend transition is a
//    state command, and draws are never reordered across one (so every draw keeps the state it was recorded under).
//  * A draw merges into the previous command when texture handle and layer match and no state command lies between them.
//  * State (clip, blend) is recorded lazily: a transition is emitted right before the next draw that needs it. Every segment carries
//    entryState = the state the backend is in when the segment starts, so segment k+1 continues exactly where k ended.
//  * Texture handles are resolved when a segment is sealed, through the resolver (the extension: this also pins the object for the
//    frame's plan). A draw whose texture cannot be resolved is dropped and counted (droppedUnresolved), the rest is submitted.
//  * Segment storage is recorder-owned and valid ONLY while IUiSegmentSink::submit() runs; it is reused (optionally poisoned) afterwards.
//    Recording calls made from inside submit()/resolve() are rejected (Reentrant), so storage in flight is never touched.
//  * Not thread-safe: one GL/UI thread, like the extension's frame calls.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>
#include "shared/graphics/GfxUi.h"
#include "shared/graphics/IUiRecorder.h"
#include "extension/graphics/ui/UiRecorderPorts.h"

namespace gfx {

// Extended quad: what core/Batch::quad accepts (per-corner colours, shader mode, radius). IUiRecorder::quad(UiQuad) maps onto it.
struct UiQuadEx {
    float x = 0, y = 0, w = 0, h = 0;
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    float tl[4] = {1, 1, 1, 1}, tr[4] = {1, 1, 1, 1}, bl[4] = {1, 1, 1, 1}, br[4] = {1, 1, 1, 1};   // RGBA per corner
    float mode = kUiModeSolid, radius = 0;
    TextureHandle texture;
    int layer = 0;
};

enum class UiReject : uint8_t { OutsideSession, Reentrant, NullVertices, Oversized, BadClip, BadBlend, TextUnsupported, TextBadString, TextBadFont, kCount };

struct UiRecorderConfig {
    uint32_t capacity = kUiMaxSegmentVertices;   // vertices per segment; clamped to 6..kUiMaxSegmentVertices (smaller values are for tests)
    bool poisonAfterSubmit = false;              // overwrite released storage with 0xDD (tests: proves nothing relies on it after submit)
};

struct UiRecorderStats {
    uint32_t segmentsSubmitted = 0;     // accepted by the sink
    uint32_t segmentsRefused = 0;       // the sink refused (or threw): the segment's data is gone, recording continues
    uint32_t commandsSubmitted = 0, verticesSubmitted = 0;
    uint32_t quads = 0, triLists = 0;   // accepted submissions
    uint32_t mergedDraws = 0;           // submissions merged into the previous draw command
    uint32_t stateCommands = 0;         // SetClip / ClearClip / SetBlend emitted
    uint32_t emptySubmissions = 0;      // tris(count <= 0): no-op, not a rejection (as Batch)
    uint32_t splitSubmissions = 0;      // oversized triangle lists split into whole-triangle pieces
    uint32_t sortedSegments = 0;        // segments in which at least one run needed sorting
    uint32_t droppedUnresolved = 0;     // draws dropped because their texture could not be resolved
    uint32_t discardedVertices = 0;     // pending vertices thrown away by begin() (as Batch::begin)
    uint32_t reentrantCalls = 0;
    uint32_t textCalls = 0, textGlyphQuads = 0, textMissingGlyphs = 0, textNotReadyGlyphs = 0, textEmpty = 0, textTruncated = 0;   // Stage 6
    uint32_t peakSegmentVertices = 0;
    uint32_t rejectedTotal = 0;
    uint32_t rejected[size_t(UiReject::kCount)] = {};
};

class UiRecorder final : public IUiRecorder {
public:
    UiRecorder(IUiSegmentSink& sink, IUiTextureResolver& resolver, const UiRecorderConfig& cfg = UiRecorderConfig())
        : sink_(sink), resolver_(resolver), cap_(clampCapacity(cfg.capacity)), chunk_((clampCapacity(cfg.capacity) / 3) * 3), poison_(cfg.poisonAfterSubmit) {}
    UiRecorder(const UiRecorder&) = delete;
    UiRecorder& operator=(const UiRecorder&) = delete;

    float globalOffsetX = 0.0f;   // added to every x at record time (screen slide transitions), as Batch::globalOffsetX

    // ---------------------------------------------------------------- IUiRecorder
    // Starts a session: pending data is discarded without drawing (as Batch::begin), state returns to the default (no clip, Alpha).
    // The segment sequence counter is NOT reset (several sessions may share one UI pass): see resetSequence().
    void begin(uint32_t width, uint32_t height) override {
        if (busy_) { ++st_.reentrantCalls; return; }
        st_.discardedVertices += used_;
        resetWork();
        cur_ = emit_ = backend_ = UiState();
        active_ = true; viewW_ = width; viewH_ = height;
    }
    void setClip(const ClipRect& r) override {
        if (!admit()) return;
        if (r.w < 0 || r.h < 0) { reject(UiReject::BadClip); return; }
        cur_.clipEnabled = true; cur_.clip = r;
    }
    void clearClip() override {
        if (!admit()) return;
        cur_.clipEnabled = false; cur_.clip = ClipRect();
    }
    void setBlend(UiBlend b) override {
        if (!admit()) return;
        if (uint8_t(b) > uint8_t(UiBlend::Opaque)) { reject(UiReject::BadBlend); return; }
        cur_.blend = b;
    }
    void quad(const UiQuad& q) override {
        UiQuadEx e;
        e.x = q.x; e.y = q.y; e.w = q.w; e.h = q.h; e.u0 = q.u0; e.v0 = q.v0; e.u1 = q.u1; e.v1 = q.v1;
        const float c[4] = {((q.rgba >> 24) & 0xFFu) / 255.f, ((q.rgba >> 16) & 0xFFu) / 255.f, ((q.rgba >> 8) & 0xFFu) / 255.f, (q.rgba & 0xFFu) / 255.f};   // 0xRRGGBBAA, as Color::rgba
        for (int i = 0; i < 4; ++i) e.tl[i] = e.tr[i] = e.bl[i] = e.br[i] = c[i];
        e.mode = q.texture.valid() ? kUiModeImage : kUiModeSolid;
        e.texture = q.texture; e.layer = q.layer;
        quadEx(e);
    }
    // Text goes through the optional IUiTextProvider (Stage 6, FontManager). Without a provider the command is rejected and counted as in
    // Stage 5 (TextUnsupported). rgba is 0xRRGGBBAA; (x, y) is the pen origin on the baseline, as Font::drawText.
    void text(FontHandle font, const char* utf8, float x, float y, uint32_t rgba, int layer) override {
        if (!admit()) return;
        if (!textProvider_) { reject(UiReject::TextUnsupported); return; }
        if (!utf8) { reject(UiReject::TextBadString); return; }
        ++st_.textCalls;
        struct Em final : IUiGlyphEmitter {
            UiRecorder& r; float c[4]; int layer;
            Em(UiRecorder& rr, uint32_t rgba, int l) : r(rr), layer(l) {
                c[0] = ((rgba >> 24) & 0xFFu) / 255.f; c[1] = ((rgba >> 16) & 0xFFu) / 255.f; c[2] = ((rgba >> 8) & 0xFFu) / 255.f; c[3] = (rgba & 0xFFu) / 255.f;
            }
            void glyph(const UiGlyphQuad& g) override {
                UiQuadEx e; e.x = g.x; e.y = g.y; e.w = g.w; e.h = g.h; e.u0 = g.u0; e.v0 = g.v0; e.u1 = g.u1; e.v1 = g.v1;
                for (int i = 0; i < 4; ++i) e.tl[i] = e.tr[i] = e.bl[i] = e.br[i] = c[i];
                e.mode = kUiModeText; e.texture = g.texture; e.layer = layer;
                r.quadCore(e);
            }
        } em(*this, rgba, layer);
        textBusy_ = true;   // the provider must not call back into the recorder; only the emitter above records
        const UiTextReport rep = textProvider_->layoutText(font, utf8, x, y, em);
        textBusy_ = false;
        if (rep.status == UiTextStatus::BadFont) { --st_.textCalls; reject(UiReject::TextBadFont); return; }
        if (rep.status == UiTextStatus::BadText) { --st_.textCalls; reject(UiReject::TextBadString); return; }
        st_.textGlyphQuads += rep.glyphs; st_.textMissingGlyphs += rep.missing; st_.textNotReadyGlyphs += rep.notReady;
        if (rep.empty) ++st_.textEmpty;
        if (rep.truncated) ++st_.textTruncated;
    }
    // Optional; null = text() is rejected (TextUnsupported). Not owned; must outlive the recorder's use. Cannot change inside a call.
    void setTextProvider(IUiTextProvider* p) { if (busy_ || textBusy_) { ++st_.reentrantCalls; return; } textProvider_ = p; }
    void end() override {
        if (busy_) { ++st_.reentrantCalls; return; }
        if (active_) { seal(); active_ = false; }
    }
    uint32_t segmentsSubmitted() const override { return st_.segmentsSubmitted; }
    uint32_t rejectedCommands() const override { return st_.rejectedTotal; }

    // ---------------------------------------------------------------- extended API (what Batch offers beyond IUiRecorder)
    void quadEx(const UiQuadEx& q) {
        if (!admit()) return;
        quadCore(q);
    }
    // Raw triangle list. count <= 0: no-op. count <= capacity: recorded whole (as Batch; the caller is responsible for count % 3 == 0 —
    // Batch behaves the same). count > capacity: split into whole-triangle pieces across segments when count % 3 == 0 (Batch wrote out
    // of bounds here); otherwise REJECTED and counted, because the pieces would not be whole triangles.
    void tris(const UiVertex* src, int32_t count, TextureHandle texture, int layer) {
        if (count <= 0) { ++st_.emptySubmissions; return; }
        if (!admit()) return;
        if (!src) { reject(UiReject::NullVertices); return; }
        uint32_t n = uint32_t(count);
        if (n <= cap_) { placeTris(src, n, texture, layer); ++st_.triLists; return; }
        if (n % 3 != 0 || chunk_ == 0) { reject(UiReject::Oversized); return; }
        ++st_.splitSubmissions; ++st_.triLists;
        seal();                                            // the pending segment goes first; the pieces then fill whole segments
        while (n > 0) { const uint32_t take = n < chunk_ ? n : chunk_; placeTris(src, take, texture, layer); src += take; n -= take; }
    }
    // Seals and submits what is pending (Batch::flush); recording continues. No-op when nothing is pending or outside a session.
    void flush() {
        if (busy_) { ++st_.reentrantCalls; return; }
        if (active_) seal();
    }
    // A new UI pass starts at segment sequence 0. Call it when the host opens the pass (beginUi); not while a session has pending data.
    void resetSequence() { if (busy_) { ++st_.reentrantCalls; return; } seq_ = 0; }

    // ---------------------------------------------------------------- diagnostics
    const UiRecorderStats& stats() const { return st_; }
    uint32_t capacity() const { return cap_; }
    uint32_t pendingVertices() const { return used_; }
    uint32_t pendingCommands() const { return uint32_t(work_.size()); }
    uint32_t nextSequence() const { return seq_; }
    bool active() const { return active_; }
    uint32_t viewportWidth() const { return viewW_; }
    uint32_t viewportHeight() const { return viewH_; }

private:
    struct Work { UiCommand cmd; TextureHandle tex; };
    struct Resolved { TextureHandle h; UiTexResolve r; BackendResourceId n; };
    struct Done {   // runs on every exit of the submit call, including a throwing sink: busy_ is cleared and the storage released
        UiRecorder& r; bool ok = false;
        explicit Done(UiRecorder& rr) : r(rr) {}
        ~Done() { r.finishSegment(ok); }
    };

    IUiSegmentSink& sink_;
    IUiTextureResolver& resolver_;
    const uint32_t cap_, chunk_;
    const bool poison_;
    std::vector<UiVertex> verts_;
    std::vector<Work> work_;
    std::vector<UiCommand> out_;
    std::vector<Resolved> cache_;
    UiSegmentPayload payload_;
    UiState cur_, emit_, backend_;     // cur_ = head of recording; emit_ = state after the last recorded command; backend_ = state the backend was left in
    uint32_t used_ = 0, seq_ = 0, viewW_ = 0, viewH_ = 0;
    bool active_ = false, busy_ = false, textBusy_ = false;
    IUiTextProvider* textProvider_ = nullptr;
    UiRecorderStats st_;

    static uint32_t clampCapacity(uint32_t c) { return c < kUiQuadVertices ? kUiQuadVertices : (c > kUiMaxSegmentVertices ? kUiMaxSegmentVertices : c); }
    static bool sameClip(const UiState& a, const UiState& b) {
        if (a.clipEnabled != b.clipEnabled) return false;
        return !a.clipEnabled || (a.clip.x == b.clip.x && a.clip.y == b.clip.y && a.clip.w == b.clip.w && a.clip.h == b.clip.h);
    }
    static void set(UiVertex& v, float x, float y, float u, float t, float lx, float ly, float hw, float hh, const float* c, const UiQuadEx& q) {
        v.x = x; v.y = y; v.u = u; v.v = t; v.lx = lx; v.ly = ly; v.hw = hw; v.hh = hh;
        v.r = c[0]; v.g = c[1]; v.b = c[2]; v.a = c[3]; v.mode = q.mode; v.radius = q.radius;
    }

    void quadCore(const UiQuadEx& q) {
        makeRoom(kUiQuadVertices);
        UiVertex* v = &verts_[used_];
        const float x = q.x + globalOffsetX, y = q.y, w = q.w, h = q.h;
        const float hw = w * 0.5f, hh = h * 0.5f;
        set(v[0], x,     y,     q.u0, q.v0, -hw, -hh, hw, hh, q.tl, q);   // TL
        set(v[1], x + w, y,     q.u1, q.v0,  hw, -hh, hw, hh, q.tr, q);   // TR
        set(v[2], x,     y + h, q.u0, q.v1, -hw,  hh, hw, hh, q.bl, q);   // BL
        set(v[3], x + w, y,     q.u1, q.v0,  hw, -hh, hw, hh, q.tr, q);   // TR (second triangle)
        set(v[4], x + w, y + h, q.u1, q.v1,  hw,  hh, hw, hh, q.br, q);   // BR
        set(v[5], x,     y + h, q.u0, q.v1, -hw,  hh, hw, hh, q.bl, q);   // BL
        appendDraw(q.texture, q.layer, used_, kUiQuadVertices);
        used_ += kUiQuadVertices; ++st_.quads;
    }
    void reject(UiReject r) { ++st_.rejected[size_t(r)]; ++st_.rejectedTotal; }
    bool admit() {
        if (busy_ || textBusy_) { ++st_.reentrantCalls; reject(UiReject::Reentrant); return false; }
        if (!active_) { reject(UiReject::OutsideSession); return false; }
        return true;
    }
    // Guarantees room for n vertices (n <= capacity): seals the pending segment first when it would overflow, then sizes the storage.
    void makeRoom(uint32_t n) {
        if (uint64_t(used_) + n > cap_) seal();
        const size_t need = size_t(used_) + n;                       // <= cap_ here
        if (verts_.size() < need) verts_.resize(std::min<size_t>(cap_, std::max<size_t>(need, verts_.size() * 2 + 1024)));
    }
    void placeTris(const UiVertex* src, uint32_t n, TextureHandle tex, int layer) {   // n <= cap_
        makeRoom(n);
        UiVertex* dst = &verts_[used_];
        for (uint32_t i = 0; i < n; ++i) { dst[i] = src[i]; dst[i].x += globalOffsetX; }
        appendDraw(tex, layer, used_, n);
        used_ += n;
    }
    void pushState(UiCmdKind k, const UiState& s) {
        Work w; w.cmd.kind = k; w.cmd.clip = s.clip; w.cmd.blend = s.blend;
        work_.push_back(w); ++st_.stateCommands;
    }
    // Appends a draw for vertices [start, start+count): emits the pending state transitions first, merges into the previous draw when allowed.
    void appendDraw(TextureHandle tex, int layer, uint32_t start, uint32_t count) {
        const size_t before = work_.size();
        if (!sameClip(cur_, emit_)) pushState(cur_.clipEnabled ? UiCmdKind::SetClip : UiCmdKind::ClearClip, cur_);
        if (cur_.blend != emit_.blend) pushState(UiCmdKind::SetBlend, cur_);
        emit_ = cur_;
        if (work_.size() == before && !work_.empty()) {
            Work& last = work_.back();
            if (last.cmd.kind == UiCmdKind::Draw && last.tex == tex && last.cmd.layer == layer && last.cmd.vertStart + last.cmd.vertCount == start) {
                last.cmd.vertCount += count; ++st_.mergedDraws; return;
            }
        }
        Work w; w.cmd.kind = UiCmdKind::Draw; w.cmd.layer = layer; w.cmd.vertStart = start; w.cmd.vertCount = count; w.tex = tex;
        work_.push_back(w);
    }
    void sortRuns() {
        const auto less = [](const Work& a, const Work& b) { return a.cmd.layer < b.cmd.layer; };
        bool any = false; size_t i = 0;
        while (i < work_.size()) {
            if (work_[i].cmd.kind != UiCmdKind::Draw) { ++i; continue; }
            size_t j = i; while (j < work_.size() && work_[j].cmd.kind == UiCmdKind::Draw) ++j;
            if (!std::is_sorted(work_.begin() + std::ptrdiff_t(i), work_.begin() + std::ptrdiff_t(j), less)) {
                std::stable_sort(work_.begin() + std::ptrdiff_t(i), work_.begin() + std::ptrdiff_t(j), less); any = true;
            }
            i = j;
        }
        if (any) ++st_.sortedSegments;
    }
    UiTexResolve resolveCached(TextureHandle h, BackendResourceId& n) {
        if (!h.valid()) { n = BackendResourceId(); return UiTexResolve::Untextured; }
        for (const Resolved& r : cache_) if (r.h == h) { n = r.n; return r.r; }          // few distinct textures per segment: a linear scan is enough
        Resolved r; r.h = h; r.r = resolver_.resolve(h, r.n);
        if (r.r != UiTexResolve::Ok) r.n = BackendResourceId();
        cache_.push_back(r); n = r.n; return r.r;
    }
    void resetWork() { used_ = 0; work_.clear(); out_.clear(); cache_.clear(); payload_ = UiSegmentPayload(); }

    // Seals the pending segment: sort, resolve, submit, release. A segment the sink refuses is counted and its data is released.
    void seal() {
        if (work_.empty()) { used_ = 0; return; }
        busy_ = true;                                  // resolver and sink must not call back into the recorder
        sortRuns();
        out_.clear(); cache_.clear();
        bool anyDraw = false;
        for (const Work& w : work_) {
            if (w.cmd.kind != UiCmdKind::Draw) { out_.push_back(w.cmd); continue; }
            BackendResourceId n;
            if (resolveCached(w.tex, n) == UiTexResolve::Rejected) { ++st_.droppedUnresolved; continue; }
            UiCommand c = w.cmd; c.texture = n; out_.push_back(c); anyDraw = true;
        }
        if (!anyDraw) { busy_ = false; resetWork(); emit_ = backend_; return; }   // nothing visible: nothing is submitted, the backend state is unchanged
        if (used_ > st_.peakSegmentVertices) st_.peakSegmentVertices = used_;
        payload_.vertices = verts_.data(); payload_.commands = out_.data();
        UiSegment seg;
        seg.sequence = seq_; seg.entryState = backend_;
        seg.data = &payload_; seg.vertexCount = used_; seg.commandCount = uint32_t(out_.size());
        seg.dataBytes = uint32_t(uiSegmentDataBytes(seg.vertexCount, seg.commandCount));
        Done d(*this);
        d.ok = sink_.submit(seg);                      // synchronous: the backend consumes the segment inside this call
    }
    void finishSegment(bool ok) {
        busy_ = false;
        if (ok) {
            ++seq_; ++st_.segmentsSubmitted; st_.commandsSubmitted += uint32_t(out_.size()); st_.verticesSubmitted += used_;
            for (const UiCommand& c : out_) {          // the backend ends the segment in the state its commands left it
                if (c.kind == UiCmdKind::SetClip) { backend_.clipEnabled = true; backend_.clip = c.clip; }
                else if (c.kind == UiCmdKind::ClearClip) { backend_.clipEnabled = false; backend_.clip = ClipRect(); }
                else if (c.kind == UiCmdKind::SetBlend) backend_.blend = c.blend;
            }
        } else ++st_.segmentsRefused;
        if (poison_) {
            if (used_) std::memset(static_cast<void*>(verts_.data()), 0xDD, size_t(used_) * sizeof(UiVertex));
            if (!out_.empty()) std::memset(static_cast<void*>(out_.data()), 0xDD, out_.size() * sizeof(UiCommand));
        }
        resetWork();
        emit_ = backend_;
    }
};

}  // namespace gfx
