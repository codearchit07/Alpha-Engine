// extension/graphics/null/NullBackend.h — recording IGfxBackend: a standalone backend component of the graphics module.
// Header-only, depends on shared/graphics and the C++ standard library. Used by host tests, the standalone demo and any
// application that wants graphics bookkeeping without a GPU. Not compiled into the app unless a host includes it.
// It models a context: any backend call other than contextCreated while no context is current is a contract violation.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include "extension/graphics/FiniteBits.h"
#include "shared/graphics/GfxUi.h"
#include "shared/graphics/IGfxBackend.h"

namespace gfx {

// ---- Stage 4.2: deterministic fault injection vocabulary (per NullBackend object, no shared state) ----
enum class BackendMethod : uint8_t {
    ContextCreated, ContextLost, Reconfigure, CreateTexture, DestroyTexture, BeginFrame, BeginPass, DrawBatch, DrawUi,
    EndPass, EndFrame, Execute, FinishFrame, PlanContractVersion, CreateGeometry, DestroyGeometry, kCount
};
// Fail        the call reports its own failure value (contextCreated -> false, createTexture -> null id).
// Throw       execute() throws std::runtime_error (only where exceptions are enabled; execute is the one documented throwing point).
// LoseContext the context dies DURING the call: the call has no effect, the backend enters the "lost, host not told yet" window.
enum class FaultKind : uint8_t { Fail, Throw, LoseContext };
struct FiredFault { BackendMethod method; uint32_t call; FaultKind kind; uint32_t seq; };   // call = 1-based index of that method's call

class NullBackend : public IGfxBackend {
public:
    std::vector<std::string> log;
    bool current = false;
    int violations = 0;
    uint64_t nextNative = 1;
    bool restartIdsPerContext = false; // ids start again at 1 in every new context (a dead context's names mean nothing)
    uint32_t planVersion = FramePlan::kContractVersion;   // simulate a backend written against another plan version
    bool recycleIds = false;          // reuse a freed id immediately (what GL does with texture names)
    std::vector<uint64_t> freeIds;
    bool throwInExecute = false;      // exception-safety tests (only where exceptions are enabled)
    const void* lastPlanAddress = nullptr;   // address only; the plan is dead once execute() returns, never dereference it later
    std::set<BackendResourceId> alive;
    std::vector<BackendResourceId> destroyed;
    std::vector<uint32_t> uiSequences;
    bool failContext = false, failTexture = false, failGeometry = false;
    int contextCreates = 0, contextLosts = 0, textureCreates = 0, geometryCreates = 0, finishCalls = 0;
    std::set<BackendResourceId> geo_alive_view() const { return geo_; }   // ids of live geometry objects
    // What createGeometry received, deep-copied during the call (the block is valid only inside it).
    struct GeoRecord { BackendResourceId id; uint32_t vertexCount = 0; uint8_t layout = 0; std::vector<float> data; };
    std::vector<GeoRecord> geometries;
    BackendOptions applied;
    Caps caps{true, 4096, 512};

    // ---------------- Stage 4.2 fault injection, counters, budget ----------------
    // Faults are one-shot and keyed by (method, absolute call index counted since construction). Scheduling is validated: a
    // fault that cannot fire, or that the method cannot express, is rejected (returns false, rejectedFaults++), never ignored.
    static constexpr size_t kMethodCount = size_t(BackendMethod::kCount);
    static constexpr bool throwSupported() {
#if defined(__cpp_exceptions) || defined(__EXCEPTIONS)
        return true;
#else
        return false;
#endif
    }
    static bool supports(BackendMethod m, FaultKind k) {
        switch (k) {
        case FaultKind::Fail:        return m == BackendMethod::ContextCreated || m == BackendMethod::CreateTexture || m == BackendMethod::CreateGeometry;
        case FaultKind::Throw:       return throwSupported() && m == BackendMethod::Execute;
        case FaultKind::LoseContext: return m != BackendMethod::ContextCreated && m != BackendMethod::ContextLost && m != BackendMethod::PlanContractVersion;
        }
        return false;
    }
    static const char* methodName(BackendMethod m) {   // a switch, not a static table: the module owns no static data (checked by run_gfx_no_global_state.sh)
        switch (m) {
        case BackendMethod::ContextCreated: return "contextCreated";   case BackendMethod::ContextLost: return "contextLost";
        case BackendMethod::Reconfigure: return "reconfigure";         case BackendMethod::CreateTexture: return "createTexture";
        case BackendMethod::DestroyTexture: return "destroyTexture";   case BackendMethod::BeginFrame: return "beginFrame";
        case BackendMethod::BeginPass: return "beginPass";             case BackendMethod::DrawBatch: return "drawBatch";
        case BackendMethod::DrawUi: return "drawUi";                   case BackendMethod::EndPass: return "endPass";
        case BackendMethod::EndFrame: return "endFrame";               case BackendMethod::Execute: return "execute";
        case BackendMethod::FinishFrame: return "finishFrame";         case BackendMethod::PlanContractVersion: return "planContractVersion";
        case BackendMethod::CreateGeometry: return "createGeometry";   case BackendMethod::DestroyGeometry: return "destroyGeometry";
        case BackendMethod::kCount: break;
        }
        return "?";
    }
    static const char* kindName(FaultKind k) { return k == FaultKind::Fail ? "fail" : k == FaultKind::Throw ? "throw" : "lose-context"; }

    bool addFault(BackendMethod m, uint32_t nth, FaultKind k) {
        bool dup = false;
        for (const Fault& f : script_) if (!f.done && f.method == m && f.nth == nth) dup = true;
        if (size_t(m) >= kMethodCount || nth == 0 || nth <= callCount_[size_t(m)] || dup || !supports(m, k)) { ++rejectedFaults; return false; }
        script_.push_back({m, nth, k, false});
        return true;
    }
    bool failIn(BackendMethod m, uint32_t k, FaultKind kind) { return size_t(m) < kMethodCount && k > 0 && addFault(m, callCount_[size_t(m)] + k, kind); }   // k-th call from now
    void clearFaults() { script_.erase(std::remove_if(script_.begin(), script_.end(), [](const Fault& f) { return !f.done; }), script_.end()); }
    size_t pendingFaults() const { size_t n = 0; for (const Fault& f : script_) if (!f.done) ++n; return n; }
    const std::vector<FiredFault>& fired() const { return fired_; }
    uint32_t rejectedFaults = 0;

    uint32_t calls(BackendMethod m) const { return size_t(m) < kMethodCount ? callCount_[size_t(m)] : 0; }
    uint32_t totalCalls() const { uint32_t n = 0; for (uint32_t c : callCount_) n += c; return n; }
    // Thread recording: every backend method records the calling thread. The contract is "GL thread only".
    std::thread::id firstThread(BackendMethod m) const { return size_t(m) < kMethodCount ? firstThread_[size_t(m)] : std::thread::id(); }
    std::thread::id lastThread(BackendMethod m) const { return size_t(m) < kMethodCount ? lastThread_[size_t(m)] : std::thread::id(); }
    size_t distinctThreads() const { return threads_.size(); }
    bool calledOnlyFrom(std::thread::id t) const { return threads_.empty() || (threads_.size() == 1 && threads_[0] == t); }

    // Backend-side resource budget (the GPU memory model): 0 = unlimited. createTexture over budget returns the null id.
    void setResourceBudget(uint32_t maxTextures, uint64_t maxBytes) { budgetTextures_ = maxTextures; budgetBytes_ = maxBytes; }
    uint64_t liveBytes() const { return liveBytes_; }
    uint32_t budgetRejections = 0;

    // The "lost, host not told yet" window: the context died (injected) but the extension has not been informed (contextLost() /
    // contextCreated() end the window). Calls in it are recorded, not counted as violations (a real driver ignores them).
    bool lostUnreported = false;
    int injectedLosses = 0, lostWindowCalls = 0, lostWindowExecutes = 0;
    // Called at the start of every backend method with its name, before any state check. Tests use it to re-enter the
    // graphics service from inside a backend callback (locking/re-entrancy tests).
    std::function<void(const char*)> hook;

    bool contextCreated(const BackendOptions& o, Caps& c) override {
        const Act a = enter(BackendMethod::ContextCreated, "contextCreated");
        if (restartIdsPerContext) { nextNative = 1; freeIds.clear(); }
        log.push_back("contextCreated");
        if (failContext || a.fail) return false;
        current = true; lostUnreported = false; liveBytes_ = 0; bytes_.clear(); geo_.clear(); geoVerts_.clear(); geoLayout_.clear(); ++contextCreates; applied = o; c = caps; return true;
    }
    void contextLost() override {
        enter(BackendMethod::ContextLost, "contextLost");
        log.push_back("contextLost"); current = false; lostUnreported = false; ++contextLosts; alive.clear(); geo_.clear(); geoVerts_.clear(); geoLayout_.clear(); bytes_.clear(); liveBytes_ = 0;
    }
    uint32_t reconfigure(const BackendOptions& o) override {
        enter(BackendMethod::Reconfigure, "reconfigure");
        if (dead()) return kEffectNone;                  // lost during/before the call: nothing applied
        uint32_t eff = kEffectNone;
        if (o.shaderVariants != applied.shaderVariants || o.shadowFilterTaps != applied.shadowFilterTaps) eff |= kEffectPrograms;
        if (o.maxTextureSize != applied.maxTextureSize) eff |= kEffectTextures;
        applied = o;
        log.push_back("reconfigure");
        return eff;
    }
    BackendResourceId createTexture(const TextureDesc& d, const PixelBlock& px) override {
        const Act a = enter(BackendMethod::CreateTexture, "createTexture");
        if (dead()) return BackendResourceId();
        if (failTexture || a.fail || !px.data) return BackendResourceId();
        const uint64_t bytes = uint64_t(d.width) * d.height * bytesPerPixel(d.format);
        if ((budgetTextures_ && alive.size() >= budgetTextures_) || (budgetBytes_ && liveBytes_ + bytes > budgetBytes_)) {
            ++budgetRejections; log.push_back("fault:budget-exhausted"); return BackendResourceId();
        }
        ++textureCreates;
        uint64_t raw;
        if (recycleIds && !freeIds.empty()) { raw = freeIds.back(); freeIds.pop_back(); } else raw = nextNative++;
        const BackendResourceId n = BackendIdAccess::make(raw);
        alive.insert(n); bytes_[n] = bytes; liveBytes_ += bytes;
        log.push_back("create:" + std::to_string(BackendIdAccess::raw(n)));
        return n;
    }
    void destroyTexture(BackendResourceId id) override {
        enter(BackendMethod::DestroyTexture, "destroyTexture");
        if (dead()) return;                              // dead context: a driver ignores the delete, nothing is recorded
        const uint64_t raw = BackendIdAccess::raw(id);
        if (geo_.count(id)) { ++violations; log.push_back("VIOLATION:destroy-wrong-kind:" + std::to_string(raw)); return; }
        if (!alive.erase(id)) { ++violations; log.push_back("VIOLATION:destroy-unknown:" + std::to_string(raw)); }
        else { auto it = bytes_.find(id); if (it != bytes_.end()) { liveBytes_ -= it->second; bytes_.erase(it); } }
        destroyed.push_back(id);
        if (recycleIds) freeIds.push_back(raw);
        log.push_back("destroy:" + std::to_string(raw));
    }
    BackendResourceId createGeometry(const GeometryDesc& d, const GeometryBlock& b) override {
        const Act a = enter(BackendMethod::CreateGeometry, "createGeometry");
        if (dead()) return BackendResourceId();
        if (failGeometry || a.fail || !b.data || b.vertexCount == 0 || b.vertexCount != d.vertexCount || b.layout != d.layout) return BackendResourceId();
        const uint64_t bytes = uint64_t(b.vertexCount) * geometryVertexBytes(b.layout);
        if (budgetBytes_ && liveBytes_ + bytes > budgetBytes_) { ++budgetRejections; log.push_back("fault:budget-exhausted"); return BackendResourceId(); }
        ++geometryCreates;
        uint64_t raw;
        if (recycleIds && !freeIds.empty()) { raw = freeIds.back(); freeIds.pop_back(); } else raw = nextNative++;
        const BackendResourceId n = BackendIdAccess::make(raw);
        alive.insert(n); geo_.insert(n); geoVerts_[n] = b.vertexCount; geoLayout_[n] = uint8_t(b.layout); bytes_[n] = bytes; liveBytes_ += bytes;
        GeoRecord r; r.id = n; r.vertexCount = b.vertexCount; r.layout = uint8_t(b.layout);
        const float* f = static_cast<const float*>(b.data); r.data.assign(f, f + size_t(b.vertexCount) * (geometryVertexBytes(b.layout) / sizeof(float)));
        geometries.push_back(std::move(r));
        log.push_back("creategeo:" + std::to_string(raw));
        return n;
    }
    void destroyGeometry(BackendResourceId id) override {
        enter(BackendMethod::DestroyGeometry, "destroyGeometry");
        if (dead()) return;
        const uint64_t raw = BackendIdAccess::raw(id);
        if (!geo_.erase(id)) { ++violations; log.push_back("VIOLATION:destroygeo-not-geometry:" + std::to_string(raw)); return; }
        geoVerts_.erase(id); geoLayout_.erase(id); alive.erase(id);
        auto it = bytes_.find(id); if (it != bytes_.end()) { liveBytes_ -= it->second; bytes_.erase(it); }
        destroyed.push_back(id);
        if (recycleIds) freeIds.push_back(raw);
        log.push_back("destroygeo:" + std::to_string(raw));
    }
    void beginFrame(uint32_t, uint32_t) override { enter(BackendMethod::BeginFrame, "beginFrame"); if (dead()) return; log.push_back("beginFrame"); }
    void beginPass(PassKind p) override { enter(BackendMethod::BeginPass, "beginPass"); if (dead()) return; log.push_back(std::string("begin:") + name(p)); }
    void drawBatch(PassKind p, const BackendDrawItem* it, uint32_t n) override {
        enter(BackendMethod::DrawBatch, "drawBatch");
        if (dead()) return;
        std::string s = std::string("batch:") + name(p) + ":";
        for (uint32_t i = 0; i < n; ++i) s += std::to_string(BackendIdAccess::raw(it[i].texture)) + (i + 1 < n ? "," : "");
        log.push_back(s);
    }
    // What drawUi consumed, decoded and DEEP-COPIED during the call (the segment and its payload are valid only inside it). Tests compare
    // this against the legacy Batch; `malformed` counts segments that fail uiSegmentWellFormed (the extension refuses those, so it stays 0).
    struct UiSegRecord {
        uint32_t sequence = 0; UiState entry; std::vector<UiVertex> vertices; std::vector<UiCommand> commands;
        const void* dataAddress = nullptr;   // address only (never dereference later): lets tests see that storage is reused after the call
    };
    std::vector<UiSegRecord> uiSegments;
    int malformedUiSegments = 0;
    void drawUi(const UiSegment& seg) override {
        enter(BackendMethod::DrawUi, "drawUi");
        if (dead()) return;
        uiSequences.push_back(seg.sequence); log.push_back("ui:" + std::to_string(seg.sequence));
        if (!uiSegmentWellFormed(seg)) { ++malformedUiSegments; ++violations; log.push_back("VIOLATION:ui-malformed"); return; }
        UiSegRecord r; r.sequence = seg.sequence; r.entry = seg.entryState; r.dataAddress = seg.data;
        if (seg.vertexCount || seg.commandCount) {
            const UiSegmentPayload* p = static_cast<const UiSegmentPayload*>(seg.data);
            if (seg.vertexCount) r.vertices.assign(p->vertices, p->vertices + seg.vertexCount);
            if (seg.commandCount) r.commands.assign(p->commands, p->commands + seg.commandCount);
        }
        uiSegments.push_back(std::move(r));
    }
    void endPass(PassKind p) override { enter(BackendMethod::EndPass, "endPass"); if (dead()) return; log.push_back(std::string("end:") + name(p)); }
    void endFrame() override { enter(BackendMethod::EndFrame, "endFrame"); if (dead()) return; log.push_back("endFrame"); }
    // Plans handed to execute(): a copy of the header, never the plan itself (it dies when execute returns).
    struct PlanRecord { uint32_t version, instance, frameIndex, epoch, width, height, passCount, resourceCount, resourcesAlive; float scale;
                        uint32_t drawCount = 0, transformCount = 0, paletteVecs = 0;
                        bool hasEnv = false; SceneEnv env;
                        uint32_t streamCount = 0, streamBytes = 0;   // v8
                        bool hasPost = false; PostEnv post; };   // v9
    std::vector<PlanRecord> plans;
    // Stage 9.3a: one record per executed pass (kind, cascade, draw count); the plan's SceneEnv is in PlanRecord.
    struct PassRecord { uint32_t plan = 0, pass = 0; PassKind kind = PassKind::Scene; uint8_t cascade = 0; uint32_t drawCount = 0; };
    std::vector<PassRecord> passLog;
    // Stage 8.2b: every draw of every executed plan, deep-copied during execute() (the plan dies when it returns).
    struct DrawRecord { uint32_t plan = 0, pass = 0; PassKind kind = PassKind::Scene; BackendResourceId geometry, texture; uint16_t flags = 0;
                        uint32_t firstVertex = 0, vertexCount = 0, instanceCount = 0; int32_t modelIndex = -1, paletteOffset = -1; uint32_t paletteVecs = 0;
                        uint64_t sortKey = 0; float alphaCut = 0.0f; std::vector<float> model, palette;
                        uint8_t pipeline = 0, topology = 0, blend = 0, depth = kDepthDefault; float color[4] = {1, 1, 1, 1}; int32_t streamIndex = -1; int32_t instanceStream = -1; };   // v8, v10
    std::vector<DrawRecord> drawLog;
    // v8: a deep copy of every stream of every executed plan (the plan dies when execute() returns). NullBackend accepts, validates and records
    // contract-valid draws; it never claims GPU execution and models no execution-time skips.
    struct StreamRecord { uint32_t plan = 0; GeometryLayout layout = GeometryLayout::PosUvColor9; std::vector<uint8_t> data; };
    std::vector<StreamRecord> streamLog;
    uint32_t planContractVersion() const override { countOnly(BackendMethod::PlanContractVersion); return planVersion; }
    void execute(const FramePlan& p) override {
        const Act a = enter(BackendMethod::Execute, "execute");
        if (dead()) { ++lostWindowExecutes; return; }    // dead context: the plan is consumed on the CPU side, nothing executes, nothing is recorded
        if (p.contractVersion != planVersion) { ++violations; log.push_back("VIOLATION:plan-version:" + std::to_string(p.contractVersion)); return; }   // never execute a plan it does not understand
        lastPlanAddress = &p;
#if defined(__cpp_exceptions) || defined(__EXCEPTIONS)
        if (throwInExecute || a.thr) throw std::runtime_error("NullBackend: execute failed");
#else
        (void)a;
#endif
        // v3 body: every reference must be internally consistent. A failure is a contract violation (the extension must never produce one).
        std::set<BackendResourceId> listed(p.resources, p.resources + p.resourceCount);
        uint32_t drawsTotal = 0;
        {   // v8: the stream table must be internally consistent (the extension must never produce a violation)
            bool badStreams = (p.streamCount > 0 && (!p.streams || (p.streamBytes > 0 && !p.streamData))) || (p.streamCount == 0 && (p.streamBytes != 0 || p.streams || p.streamData));
            for (uint32_t i = 0; !badStreams && i < p.streamCount; ++i) {
                const StreamPlan& sp = p.streams[i]; const uint32_t stride = geometryVertexBytes(sp.layout);
                badStreams = stride == 0 || sp.bytes % stride != 0 || sp.offset % kStreamAlign != 0 || uint64_t(sp.offset) + sp.bytes > p.streamBytes;
            }
            if (!badStreams && p.streamCount > 0 && reinterpret_cast<uintptr_t>(p.streamData) % 16 != 0) badStreams = true;
            if (badStreams) { ++violations; log.push_back("VIOLATION:plan-streams"); return; }
            for (uint32_t i = 0; i < p.streamCount; ++i) {
                StreamRecord r; r.plan = uint32_t(plans.size()); r.layout = p.streams[i].layout;
                const unsigned char* b = static_cast<const unsigned char*>(p.streamData) + p.streams[i].offset;
                r.data.assign(b, b + p.streams[i].bytes); streamLog.push_back(std::move(r));
            }
        }
        for (uint32_t pi = 0; pi < p.passCount; ++pi) {
            const PassPlan& ps = p.passes[pi];
            if (ps.kind == PassKind::Post) {   // v9: no draws, no cascade, a PostEnv, and it is the last pass (the extension must never produce a violation)
                if (ps.drawCmdCount != 0 || ps.cascade != 0 || !p.hasPost || pi + 1 != p.passCount) { ++violations; log.push_back("VIOLATION:plan-pass-post"); continue; }
                passLog.push_back({uint32_t(plans.size()), pi, ps.kind, ps.cascade, 0});
                continue;
            }
            if (ps.kind != PassKind::Shadow && ps.kind != PassKind::Scene && ps.kind != PassKind::Sky) { ++violations; log.push_back("VIOLATION:plan-pass-kind"); continue; }
            {   // v4: environment and cascade rules (the extension must never produce a violation)
                bool badPass = false;
                if (ps.kind == PassKind::Scene || ps.kind == PassKind::Sky) badPass = ps.cascade != 0 || (ps.drawCmdCount > 0 && !p.hasEnv);
                else badPass = ps.cascade >= kShadowCascades || (ps.drawCmdCount > 0 && (!p.hasEnv || !p.env.shadow.enabled || !p.env.shadow.cascade[ps.cascade < kShadowCascades ? ps.cascade : 0].active));
                if (badPass) { ++violations; log.push_back("VIOLATION:plan-pass-env"); continue; }
                passLog.push_back({uint32_t(plans.size()), pi, ps.kind, ps.cascade, ps.drawCmdCount});
            }
            for (uint32_t di = 0; di < ps.drawCmdCount; ++di) {
                const DrawCmd& d = ps.drawCmds[di]; bool bad = false;
                const bool isStream = d.streamIndex >= 0;
                GeometryLayout layout = GeometryLayout::PosNormalUv8; uint64_t srcVerts = 0;
                if (d.streamIndex < -1 || (isStream && uint32_t(d.streamIndex) >= p.streamCount) || (isStream && d.geometry.isValid())) bad = true;
                else if (isStream) { const StreamPlan& sp = p.streams[d.streamIndex]; layout = sp.layout; srcVerts = sp.bytes / geometryVertexBytes(sp.layout); }
                else {
                    auto gv = geoVerts_.find(d.geometry);
                    if (!geo_.count(d.geometry) || gv == geoVerts_.end()) bad = true;
                    else { srcVerts = gv->second; layout = GeometryLayout(geoLayout_.at(d.geometry)); }
                    if (!listed.count(d.geometry)) bad = true;
                }
                // v8 draw state: enum ranges, colour, the combination tables (pass kind, pipeline, topology, layout, blend, depth, flags), vertex count
                if (d.pipeline > uint8_t(DrawPipeline::Flat) || d.topology > uint8_t(DrawTopology::Lines) || d.blend > uint8_t(DrawBlend::Additive) || (d.depth & ~kDepthBitsAll) != 0) bad = true;
                if (!bad) {
                    const DrawPipeline pipe = DrawPipeline(d.pipeline);
                    const bool finite = allFiniteBits(d.color, 4);
                    if (!finite || (pipe != DrawPipeline::Flat && !drawColorIsDefault(d.color))) bad = true;
                    const bool existing = layout == GeometryLayout::PosNormalUv8 || layout == GeometryLayout::PosNormalUv8Skin8;
                    const bool defState = d.topology == uint8_t(DrawTopology::Triangles) && d.blend == uint8_t(DrawBlend::Opaque) && d.depth == kDepthDefault;
                    const bool plain = d.material.flags == 0 && d.modelIndex == -1 && d.paletteOffset == -1 && d.paletteVecs == 0;
                    bool combo;
                    if (ps.kind != PassKind::Scene) combo = pipe == DrawPipeline::Lit && !isStream && defState && existing;
                    else if (pipe == DrawPipeline::Lit) combo = defState && existing;
                    else if (pipe == DrawPipeline::Unlit) combo = d.topology == uint8_t(DrawTopology::Triangles) && layout == GeometryLayout::PosUvColor9 && (d.blend == uint8_t(DrawBlend::Alpha) || d.blend == uint8_t(DrawBlend::Additive)) && plain;
                    else combo = d.topology == uint8_t(DrawTopology::Lines) && layout == GeometryLayout::Pos3 && d.blend == uint8_t(DrawBlend::Opaque) && plain && !d.material.texture.isValid();
                    if (combo && d.instanceStream >= 0) combo = ps.kind == PassKind::Scene && pipe == DrawPipeline::Lit && !isStream && layout == GeometryLayout::PosNormalUv8 && (d.material.flags & ~uint16_t(kMatAlphaTest | kMatDoubleSided)) == 0 && d.modelIndex == -1 && d.paletteOffset == -1 && d.paletteVecs == 0;   // v10
                    if (!combo) bad = true;
                    if (d.instanceStream < -1 || (d.instanceStream >= 0 && (uint32_t(d.instanceStream) >= p.streamCount || p.streams[d.instanceStream].layout != GeometryLayout::Inst6
                        || d.instanceCount == 0 || d.instanceCount > kMaxInstancesPerDraw || d.instanceCount > p.streams[d.instanceStream].bytes / geometryVertexBytes(GeometryLayout::Inst6)))) bad = true;   // v10
                    if (d.instanceStream == -1 && d.instanceCount != 1) bad = true;
                    if (!drawVertexCountValid(DrawTopology(d.topology), d.vertexCount) || uint64_t(d.firstVertex) + d.vertexCount > srcVerts) bad = true;
                }
                if (d.material.texture.isValid() && (!alive.count(d.material.texture) || geo_.count(d.material.texture) || !listed.count(d.material.texture))) bad = true;
                if (d.modelIndex < -1 || (d.modelIndex >= 0 && uint32_t(d.modelIndex) >= p.transformCount)) bad = true;
                const bool skinned = (d.material.flags & kMatSkinned) != 0;
                if (skinned && (d.paletteOffset < 0 || uint64_t(d.paletteOffset) + d.paletteVecs > p.paletteVecs)) bad = true;
                if (skinned && !bad && (d.paletteVecs % 3 != 0 || d.paletteVecs == 0 || d.paletteVecs > kMaxBoneVecs || layout != GeometryLayout::PosNormalUv8Skin8)) bad = true;   // v6
                if (!skinned && (d.paletteOffset != -1 || d.paletteVecs != 0)) bad = true;
                if (bad) { ++violations; log.push_back("VIOLATION:plan-draw"); continue; }
                DrawRecord r; r.plan = uint32_t(plans.size()); r.pass = pi; r.kind = ps.kind; r.geometry = d.geometry; r.texture = d.material.texture; r.flags = d.material.flags;
                r.firstVertex = d.firstVertex; r.vertexCount = d.vertexCount; r.instanceCount = d.instanceCount; r.modelIndex = d.modelIndex;
                r.paletteOffset = d.paletteOffset; r.paletteVecs = d.paletteVecs; r.sortKey = d.sortKey; r.alphaCut = d.alphaCut;
                r.pipeline = d.pipeline; r.topology = d.topology; r.blend = d.blend; r.depth = d.depth; std::memcpy(r.color, d.color, sizeof r.color); r.streamIndex = d.streamIndex; r.instanceStream = d.instanceStream;
                if (d.modelIndex >= 0) r.model.assign(p.transforms + size_t(d.modelIndex) * 16, p.transforms + size_t(d.modelIndex) * 16 + 16);
                if (skinned) r.palette.assign(p.palette + size_t(d.paletteOffset) * 4, p.palette + (size_t(d.paletteOffset) + d.paletteVecs) * 4);
                drawLog.push_back(std::move(r)); ++drawsTotal;
            }
        }
        uint32_t aliveRes = 0;
        for (uint32_t i = 0; i < p.resourceCount; ++i) {   // every object a plan depends on must still exist while it executes
            if (alive.count(p.resources[i])) ++aliveRes;
            else { ++violations; log.push_back("VIOLATION:plan-dead-resource"); }
        }
        plans.push_back({p.contractVersion, uint32_t(p.instance), p.frameIndex, p.contextEpoch, p.viewportWidth, p.viewportHeight, p.passCount, p.resourceCount, aliveRes, p.resolutionScale, drawsTotal, p.transformCount, p.paletteVecs, p.hasEnv != 0, p.hasEnv ? p.env : SceneEnv(), p.streamCount, p.streamBytes, p.hasPost != 0, p.hasPost ? p.post : PostEnv()});
        log.push_back("execute:" + std::to_string(p.frameIndex));
    }
    void finishFrame() override { enter(BackendMethod::FinishFrame, "finishFrame"); if (dead()) return; ++finishCalls; log.push_back("finishFrame"); }

    void clearLog() { log.clear(); }
    bool has(const std::string& s) const { for (auto& l : log) if (l == s) return true; return false; }
    int count(const std::string& prefix) const { int c = 0; for (auto& l : log) if (l.compare(0, prefix.size(), prefix) == 0) ++c; return c; }

private:
    struct Fault { BackendMethod method; uint32_t nth; FaultKind kind; bool done; };
    struct Act { bool fail = false, thr = false; };
    std::vector<Fault> script_;
    std::vector<FiredFault> fired_;
    mutable uint32_t callCount_[kMethodCount] = {};
    mutable std::thread::id firstThread_[kMethodCount], lastThread_[kMethodCount];
    mutable std::vector<std::thread::id> threads_;
    uint32_t seq_ = 0, budgetTextures_ = 0;
    uint64_t budgetBytes_ = 0, liveBytes_ = 0;
    std::map<BackendResourceId, uint64_t> bytes_;
    std::set<BackendResourceId> geo_;
    std::map<BackendResourceId, uint32_t> geoVerts_;
    std::map<BackendResourceId, uint8_t> geoLayout_;

    bool dead() const { return !current && lostUnreported; }
    void countOnly(BackendMethod m) const {
        const size_t i = size_t(m); ++callCount_[i];
        const std::thread::id me = std::this_thread::get_id();
        if (firstThread_[i] == std::thread::id()) firstThread_[i] = me;
        lastThread_[i] = me;
        if (std::find(threads_.begin(), threads_.end(), me) == threads_.end()) threads_.push_back(me);
    }
    void loseNow() { current = false; lostUnreported = true; ++injectedLosses; alive.clear(); geo_.clear(); geoVerts_.clear(); bytes_.clear(); liveBytes_ = 0; log.push_back("fault:context-lost"); }
    // Every backend method starts here: count + thread, the test hook (before any state check, as before), the scripted fault for
    // THIS call, then the context-state check. Violations are real contract breaks; calls in the lost window are not.
    Act enter(BackendMethod m, const char* what) {
        countOnly(m); ++seq_;
        if (hook) hook(what);
        Act a; bool lose = false;
        for (Fault& f : script_) {
            if (f.done || f.method != m || f.nth != callCount_[size_t(m)]) continue;
            f.done = true; fired_.push_back({m, f.nth, f.kind, seq_});
            log.push_back(std::string("fault:") + methodName(m) + "#" + std::to_string(f.nth) + ":" + kindName(f.kind));
            if (f.kind == FaultKind::Fail) a.fail = true; else if (f.kind == FaultKind::Throw) a.thr = true; else lose = true;
            break;
        }
        const bool lifecycle = (m == BackendMethod::ContextCreated || m == BackendMethod::ContextLost);
        if (!lifecycle) {
            if (!current && !lostUnreported) { ++violations; log.push_back(std::string("VIOLATION:no-context:") + what); }
            else if (!current) { ++lostWindowCalls; log.push_back(std::string("lostwindow:") + what); }
        }
        if (lose) loseNow();
        return a;
    }
    static const char* name(PassKind p) {
        switch (p) { case PassKind::Shadow: return "Shadow"; case PassKind::Scene: return "Scene";
                     case PassKind::Post: return "Post"; case PassKind::Sky: return "Sky"; default: return "Ui"; }
    }
};

}  // namespace gfx
