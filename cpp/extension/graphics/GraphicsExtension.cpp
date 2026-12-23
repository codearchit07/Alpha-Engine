#include "extension/graphics/GraphicsExtension.h"
#include "extension/graphics/FiniteBits.h"
#include <chrono>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace gfx {

// Serialises GL-thread operations. A call made from the thread that already owns the section (i.e. from inside a backend,
// provider, asset or event callback) is reported as re-entrant and never blocks.
class GraphicsExtension::ExecGuard {
public:
    ExecGuard(GraphicsExtension& e, bool& reentrant) : e_(e) {
        reentrant = (e.execOwner_.load() == std::this_thread::get_id());
        if (!reentrant) { e.execMtx_.lock(); e.execOwner_.store(std::this_thread::get_id()); held_ = true; }
    }
    ~ExecGuard() { if (held_) { e_.execOwner_.store(std::thread::id()); e_.execMtx_.unlock(); } }
    ExecGuard(const ExecGuard&) = delete;
    ExecGuard& operator=(const ExecGuard&) = delete;
private:
    GraphicsExtension& e_;
    bool held_ = false;
};

// Consumes the sealed plan: the arena is released when this goes out of scope, whether execute() returned or threw (the
// build may have exceptions enabled; there is no try/catch so the module also builds with -fno-exceptions). A plan whose
// execute() threw is Failed: counted, frame state Failed, never retried and never presented.
class GraphicsExtension::PlanGuard {
public:
    explicit PlanGuard(GraphicsExtension& e) : e_(e) {}
    ~PlanGuard() {
        if (executed) { e_.releasePlan(PlanEnd::Consumed); return; }
        e_.releasePlan(PlanEnd::Failed);                      // execute() threw: never retried, never presented
        e_.frame_.store(uint8_t(FrameState::Failed));          // only abortFrame() (or a lifecycle event) leaves this state
    }
    bool executed = false;
    PlanGuard(const PlanGuard&) = delete;
    PlanGuard& operator=(const PlanGuard&) = delete;
private:
    GraphicsExtension& e_;
};

GraphicsExtension::GraphicsExtension(InstanceId id, IGfxBackend& backend, const GraphicsConfig& cfg, IAssetSource* assets,
                                     uint32_t maxGeneration)
    : id_(id), backend_(backend), assets_(assets), textures_(id, maxGeneration), geometries_(id, maxGeneration), config_(cfg) { abortOnInvariant_ = cfg.abortOnInvariant; adoptIdPolicy(); }

GraphicsExtension::GraphicsExtension(InstanceId id, IGfxBackend& backend, const GraphicsConfig& cfg, const HostServices& host,
                                     uint32_t maxGeneration)
    : id_(id), backend_(backend), assets_(host.assets), host_(host), textures_(id, maxGeneration), geometries_(id, maxGeneration), config_(cfg) { abortOnInvariant_ = cfg.abortOnInvariant; adoptIdPolicy(); }

// An instance id outside 1..kMaxInstanceId cannot be told apart from another instance's (0) or would not fit a handle (> 20 bits).
// Such an instance is born Closed: every operation is rejected exactly as after shutdown, and nothing ever touches the backend.
void GraphicsExtension::adoptIdPolicy() {
    if (id_ != 0 && id_ <= kMaxInstanceId) return;
    invalidId_ = true;
    instState_.store(uint8_t(InstanceState::Closed));
    if (host_.log) {
        char b[96];
        std::snprintf(b, sizeof b, "graphics[%u]: invalid instance id (valid: 1..%u): instance is closed", unsigned(id_), unsigned(kMaxInstanceId));
        host_.log->log(LogLevel::Error, b);
    }
}

GraphicsExtension::~GraphicsExtension() = default;

// ------------------------------------------------------------------ callbacks out, diagnostics
void GraphicsExtension::dispatch(std::vector<EventFn>& ev) {
    if (ev.empty()) return;
    IGraphicsEvents* l;
    { std::lock_guard<std::mutex> g(stateMtx_); l = events_; }
    if (l) for (auto& f : ev) f(*l);   // no lock held
    ev.clear();
}

void GraphicsExtension::hostLog(LogLevel lv, const char* msg) { if (host_.log) host_.log->log(lv, msg); }

int64_t GraphicsExtension::nowMicros() {
    if (host_.platform) return host_.platform->nowMicros();
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// ------------------------------------------------------------------ frame plan (Stage 4.6)
void GraphicsExtension::sealPlan() {
    arena_.release();                                   // defensive: a plan never outlives its frame
    FramePlan* p = arena_.create<FramePlan>();
    p->instance = id_; p->frameIndex = frameSnap_.frameIndex; p->contextEpoch = frameSnap_.epoch;
    p->viewportWidth = frameSnap_.width; p->viewportHeight = frameSnap_.height; p->resolutionScale = frameSnap_.scale;
    p->passes = nullptr; p->passCount = 0;
    if (haveSubmission_) {                              // stage 8.2b: embed the validated submission (copied: the arena owns the plan)
        PassPlan* ps = stagedPasses_.empty() ? nullptr : arena_.createArray<PassPlan>(uint32_t(stagedPasses_.size()));
        DrawCmd* ds = stagedDraws_.empty() ? nullptr : arena_.createArray<DrawCmd>(uint32_t(stagedDraws_.size()));
        for (size_t i = 0; i < stagedDraws_.size(); ++i) ds[i] = stagedDraws_[i];
        for (size_t i = 0; i < stagedPasses_.size(); ++i) { ps[i].kind = stagedPasses_[i].kind; ps[i].drawCmds = ds ? ds + stagedPasses_[i].first : nullptr; ps[i].drawCmdCount = stagedPasses_[i].count; ps[i].cascade = stagedPasses_[i].cascade; }
        p->passes = ps; p->passCount = uint32_t(stagedPasses_.size());
        if (!stagedTransforms_.empty()) { float* t = arena_.createArray<float>(uint32_t(stagedTransforms_.size())); for (size_t i = 0; i < stagedTransforms_.size(); ++i) t[i] = stagedTransforms_[i]; p->transforms = t; p->transformCount = uint32_t(stagedTransforms_.size() / 16); }
        if (!stagedPalette_.empty()) { float* t = arena_.createArray<float>(uint32_t(stagedPalette_.size())); for (size_t i = 0; i < stagedPalette_.size(); ++i) t[i] = stagedPalette_[i]; p->palette = t; p->paletteVecs = uint32_t(stagedPalette_.size() / 4); }
        if (stagedHasEnv_) { p->hasEnv = 1; p->env = stagedEnv_; }
        if (stagedHasPost_) { p->hasPost = 1; p->post = stagedPost_; }
        if (!stagedStreams_.empty()) {   // v8: the arena owns the frame's streams (16-byte aligned base; every stream offset is a multiple of kStreamAlign)
            StreamPlan* sp = arena_.createArray<StreamPlan>(uint32_t(stagedStreams_.size()));
            for (size_t i = 0; i < stagedStreams_.size(); ++i) sp[i] = stagedStreams_[i];
            unsigned char* sd2 = static_cast<unsigned char*>(arena_.allocate(stagedStreamData_.size(), 16));
            if (!stagedStreamData_.empty()) std::memcpy(sd2, stagedStreamData_.data(), stagedStreamData_.size());
            p->streams = sp; p->streamCount = uint32_t(stagedStreams_.size()); p->streamData = sd2; p->streamBytes = uint32_t(stagedStreamData_.size());
        }
        haveSubmission_ = false; stagedHasEnv_ = false; stagedHasPost_ = false; stagedPasses_.clear(); stagedDraws_.clear(); stagedTransforms_.clear(); stagedPalette_.clear();
        stagedStreams_.clear(); stagedStreamData_.clear();
    }
    std::sort(frameRefs_.begin(), frameRefs_.end());
    frameRefs_.erase(std::unique(frameRefs_.begin(), frameRefs_.end()), frameRefs_.end());
    if (!frameRefs_.empty()) {
        BackendResourceId* r = arena_.createArray<BackendResourceId>(uint32_t(frameRefs_.size()));
        for (size_t i = 0; i < frameRefs_.size(); ++i) { r[i] = frameRefs_[i]; pins_.pin(frameRefs_[i]); }
        p->resources = r; p->resourceCount = uint32_t(frameRefs_.size());
    }
    frameRefs_.clear();
    plan_ = p;
    std::lock_guard<std::mutex> g(stateMtx_);
    ++plansSealed_; planLiveBytes_ = arena_.liveBytes(); planPeakBytes_ = arena_.peakBytes(); pinsLive_ = pins_.totalPins();
}

void GraphicsExtension::releasePlan(PlanEnd how) {
    if (!plan_) return;
    for (uint32_t i = 0; i < plan_->resourceCount; ++i) pins_.unpin(plan_->resources[i]);   // before the arena goes away
    plan_ = nullptr;
    arena_.release();
    std::lock_guard<std::mutex> g(stateMtx_);
    if (how == PlanEnd::Consumed) ++plansConsumed_; else if (how == PlanEnd::Failed) ++plansFailed_; else ++plansDiscarded_;
    planLiveBytes_ = 0; pinsLive_ = pins_.totalPins();
}

void GraphicsExtension::invariant(const char* what) {
    { std::lock_guard<std::mutex> g(stateMtx_); ++invariants_; }
    if (host_.log) {
        char b[160];
        std::snprintf(b, sizeof b, "graphics[%u]: invariant violated: %s", unsigned(id_), what);
        host_.log->log(LogLevel::Error, b);
    }
    if (abortOnInvariant_) std::abort();
}

void GraphicsExtension::noteRejectLocked(RejectReason r, RejectScope sc, uint32_t pass, uint32_t item) {
    RejectRecord rec;
    rec.instance = id_; rec.reason = r; rec.scope = sc; rec.frameIndex = frameIndex_; rec.sequence = ++rejectTotal_; rec.passIndex = pass; rec.itemIndex = item;
    ++rejectByReason_[uint32_t(r)];
    rejectRing_[(rec.sequence - 1) % kRejectRingSize] = rec;
}

void GraphicsExtension::discardStagedStreams() {
    if (stagedStreams_.empty() && stagedStreamData_.empty()) return;
    {   std::lock_guard<std::mutex> g(stateMtx_);
        streamsDiscarded_ += uint32_t(stagedStreams_.size()); streamBytesDiscarded_ += stagedStreamData_.size(); }
    stagedStreams_.clear(); stagedStreamData_.clear();
}

void GraphicsExtension::noteMisuse(MisuseKind k) {
    MisuseRecord r;
    IGraphicsEvents* l;
    {
        std::lock_guard<std::mutex> g(stateMtx_);
        r.instance = id_; r.kind = k; r.frameState = FrameState(frame_.load()); r.frameIndex = frameIndex_;
        r.sequence = ++misuseTotal_;
        ++misuseByKind_[uint32_t(k)];
        ring_[(r.sequence - 1) % kMisuseRingSize] = r;
        l = events_;
    }
    if (l) l->onMisuse(r);   // no lock held
    if (host_.log) {
        char b[112];
        std::snprintf(b, sizeof b, "graphics[%u]: misuse kind=%u frameState=%u frame=%u", unsigned(r.instance), unsigned(r.kind), unsigned(r.frameState), unsigned(r.frameIndex));
        host_.log->log(LogLevel::Warn, b);
    }
}

void GraphicsExtension::setEvents(IGraphicsEvents* l) { std::lock_guard<std::mutex> g(stateMtx_); events_ = l; }

// ------------------------------------------------------------------ resources (any thread)
TextureResult GraphicsExtension::createTexture(const TextureDesc& desc, const PixelBlock* pixels) {
    std::vector<EventFn> ev;
    TextureResult res;
    {
        std::lock_guard<std::mutex> g(stateMtx_);
        if (instState_.load() >= uint8_t(InstanceState::ShuttingDown)) { res.reason = FailReason::InstanceClosed; return res; }
        const uint64_t bytes = uint64_t(desc.width) * desc.height * bytesPerPixel(desc.format);
        const RecreateKind k = desc.policy.kind;
        bool ok = desc.width > 0 && desc.height > 0 && desc.width <= 65535 && desc.height <= 65535;
        if (pixels) ok = ok && pixels->data && pixels->width == desc.width && pixels->height == desc.height && pixels->format == desc.format;
        if (k == RecreateKind::Retained || k == RecreateKind::Skip) ok = ok && pixels;      // no other source of pixels
        if (k == RecreateKind::FromSource) ok = ok && desc.policy.source;
        if (k == RecreateKind::FromAsset) ok = ok && !desc.policy.assetPath.empty();
        if (!ok) { res.reason = FailReason::InvalidArgument; return res; }

        if (k == RecreateKind::Retained && retainedBytes_ + bytes > config_.retainedTextureBudgetBytes) {
            ++rejectedBudget_;
            res.reason = FailReason::BudgetExceeded;
            ev.push_back([=](IGraphicsEvents& e) { e.onCreateRejected(FailReason::BudgetExceeded, bytes); });
        } else {
            TextureRec rec;
            rec.desc = desc;
            if (pixels) rec.pixels = std::make_shared<std::vector<uint8_t>>(pixels->data, pixels->data + bytes);
            if (k == RecreateKind::Retained) rec.retainedBytes = bytes;
            TextureHandle h = textures_.allocate(std::move(rec));
            if (!h.valid()) res.reason = FailReason::NoCapacity;
            else {
                retainedBytes_ += (k == RecreateKind::Retained) ? bytes : 0;
                queue_.push_back({ReqKind::Create, h, BackendResourceId()});
                res.handle = h;
            }
        }
    }
    dispatch(ev);
    return res;
}

bool GraphicsExtension::destroyTexture(TextureHandle h) {
    bool wrongInstance = false, ok = false;
    {
        std::lock_guard<std::mutex> g(stateMtx_);
        const HandleCheck c = textures_.check(h);
        if (c != HandleCheck::Ok) {
            if (c == HandleCheck::WrongInstance) { ++crossInstance_; wrongInstance = true; } else ++rejectedHandles_;
        } else {
            TextureRec rec;
            textures_.release(h, &rec);
            retainedBytes_ -= rec.retainedBytes;
            // A resource whose creation is in flight on the GL thread has native == 0 here; its commit detects the stale
            // handle and destroys the orphaned native object afterwards.
            if (rec.native.isValid() && hasContext_) queue_.push_back({ReqKind::DestroyNative, TextureHandle(), rec.native});
            ok = true;
        }
    }
    if (wrongInstance) invariant("handle used with a graphics instance that did not mint it");   // no lock held
    return ok;
}

bool GraphicsExtension::textureState(TextureHandle h, ResourceState& out) const {
    std::lock_guard<std::mutex> g(stateMtx_);
    const TextureRec* r = textures_.get(h);
    if (!r) return false;
    out = r->state;
    return true;
}

// ------------------------------------------------------------------ geometry (any thread) — stage 8.2a
GeometryResult GraphicsExtension::createGeometry(const GeometryDesc& desc, const GeometryBlock* data) {
    std::vector<EventFn> ev;
    GeometryResult res;
    {
        std::lock_guard<std::mutex> g(stateMtx_);
        if (instState_.load() >= uint8_t(InstanceState::ShuttingDown)) { res.reason = FailReason::InstanceClosed; return res; }
        const uint32_t stride = geometryVertexBytes(desc.layout);
        const uint64_t bytes = uint64_t(desc.vertexCount) * stride;
        const RecreateKind k = desc.policy.kind;
        bool ok = stride != 0 && desc.layout != GeometryLayout::Inst6 && geometryCreateCountValid(desc.layout, desc.vertexCount);   // v8: nonzero, at most kGeometryMaxVertices; triangle layouts a multiple of 3, Pos3 any count (its draws are checked per topology)
        if (data) ok = ok && data->data && data->vertexCount == desc.vertexCount && data->layout == desc.layout;
        if (k == RecreateKind::Retained || k == RecreateKind::Skip) ok = ok && data;      // no other source of vertices
        if (k == RecreateKind::FromSource) ok = ok && desc.policy.source;
        if (k == RecreateKind::FromAsset) ok = false;                                     // not valid for geometry
        if (!ok) { res.reason = FailReason::InvalidArgument; return res; }

        if (k == RecreateKind::Retained && retainedGeoBytes_ + bytes > config_.retainedGeometryBudgetBytes) {
            ++rejectedGeoBudget_;
            res.reason = FailReason::BudgetExceeded;
            ev.push_back([=](IGraphicsEvents& e) { e.onCreateRejected(FailReason::BudgetExceeded, bytes); });
        } else {
            GeometryRec rec;
            rec.desc = desc;
            if (data) {
                const uint8_t* b = static_cast<const uint8_t*>(data->data);
                rec.data = std::make_shared<std::vector<uint8_t>>(b, b + bytes);
            }
            if (k == RecreateKind::Retained) rec.retainedBytes = bytes;
            GeometryHandle h = geometries_.allocate(std::move(rec));
            if (!h.valid()) res.reason = FailReason::NoCapacity;
            else {
                if (k == RecreateKind::Retained) retainedGeoBytes_ += bytes;
                gqueue_.push_back({true, h, BackendResourceId()});
                res.handle = h;
            }
        }
    }
    dispatch(ev);
    return res;
}

bool GraphicsExtension::destroyGeometry(GeometryHandle h) {
    bool wrongInstance = false, ok = false;
    {
        std::lock_guard<std::mutex> g(stateMtx_);
        const HandleCheck c = geometries_.check(h);
        if (c != HandleCheck::Ok) {
            if (c == HandleCheck::WrongInstance) { ++crossInstance_; wrongInstance = true; } else ++rejectedHandles_;
        } else {
            GeometryRec rec;
            geometries_.release(h, &rec);
            retainedGeoBytes_ -= rec.retainedBytes;
            if (rec.native.isValid() && hasContext_) gqueue_.push_back({false, GeometryHandle(), rec.native});
            ok = true;
        }
    }
    if (wrongInstance) invariant("handle used with a graphics instance that did not mint it");   // no lock held
    return ok;
}

bool GraphicsExtension::geometryState(GeometryHandle h, ResourceState& out) const {
    std::lock_guard<std::mutex> g(stateMtx_);
    const GeometryRec* r = geometries_.get(h);
    if (!r) return false;
    out = r->state;
    return true;
}

bool GraphicsExtension::snapshotGeo(GeometryHandle h, GeoWork& w) {
    std::lock_guard<std::mutex> g(stateMtx_);
    GeometryRec* r = geometries_.get(h);
    if (!r || (r->state != ResourceState::Pending && r->state != ResourceState::Lost)) return false;
    w.h = h; w.desc = r->desc; w.data = r->data;
    return true;
}

// NO lock held: provider and backend are external code.
GraphicsExtension::CreateOutcome GraphicsExtension::executeGeo(const GeoWork& w) {
    CreateOutcome out;
    GeometryBlock blk;
    enum { None, Own, Source } src = None;
    if (w.data && !w.data->empty()) {
        blk.data = w.data->data(); blk.vertexCount = w.desc.vertexCount; blk.layout = w.desc.layout; src = Own;
    } else if (w.desc.policy.kind == RecreateKind::FromSource) {
        if (w.desc.policy.source && w.desc.policy.source->provide(blk)) src = Source;
    }
    if (src == None) { out.why = FailReason::SourceMissing; return out; }
    const bool okBlock = blk.data && blk.vertexCount == w.desc.vertexCount && blk.layout == w.desc.layout;
    BackendResourceId n = okBlock ? backend_.createGeometry(w.desc, blk) : BackendResourceId();
    if (src == Source) w.desc.policy.source->endProvide();
    if (!n.isValid()) { out.why = okBlock ? FailReason::BackendFailed : FailReason::InvalidArgument; return out; }
    out.ok = true; out.native = n;
    return out;
}

bool GraphicsExtension::commitGeo(GeometryHandle h, const CreateOutcome& o, std::vector<EventFn>& ev, bool& orphan) {
    std::lock_guard<std::mutex> g(stateMtx_);
    GeometryRec* r = geometries_.get(h);
    orphan = false;
    if (!r) { orphan = o.ok; return false; }
    if (o.ok) { r->native = o.native; r->state = ResourceState::Ready; }
    else {
        r->native = BackendResourceId(); r->state = ResourceState::Failed;
        const FailReason why = o.why;
        ev.push_back([=](IGraphicsEvents& e) { e.onGeometryFailed(h, why); });
    }
    if (r->desc.policy.kind != RecreateKind::Retained) r->data.reset();   // temporary copy no longer needed
    return true;
}

GraphicsExtension::Realized GraphicsExtension::realizeGeo(GeometryHandle h, std::vector<EventFn>& ev) {
    GeoWork w;
    if (!snapshotGeo(h, w)) return Realized::Skipped;
    const CreateOutcome out = executeGeo(w);
    bool orphan = false;
    const bool applied = commitGeo(h, out, ev, orphan);
    if (orphan && out.native.isValid()) backend_.destroyGeometry(out.native);   // destroyed while being created: no leak, no lock held
    if (!applied) return Realized::Orphaned;
    return out.ok ? Realized::Created : Realized::Failed;
}

void GraphicsExtension::drainGeoQueue(std::vector<EventFn>& ev) {
    std::vector<GeoRequest> q;
    { std::lock_guard<std::mutex> g(stateMtx_); q.swap(gqueue_); }
    std::vector<GeoRequest> keep;
    for (const GeoRequest& rq : q) {
        if (rq.create) realizeGeo(rq.handle, ev);
        else if (pins_.isPinned(rq.native)) keep.push_back(rq);
        else backend_.destroyGeometry(rq.native);
    }
    if (!keep.empty()) {
        std::lock_guard<std::mutex> g(stateMtx_);
        deferredByPlan_ += uint32_t(keep.size());
        gqueue_.insert(gqueue_.begin(), keep.begin(), keep.end());
    }
}

std::vector<GeometryHandle> GraphicsExtension::collectGeoHandles() {
    std::vector<GeometryHandle> hs;
    std::lock_guard<std::mutex> g(stateMtx_);
    geometries_.forEach([&](GeometryHandle h, GeometryRec& r) {
        if (r.state == ResourceState::Lost && r.desc.policy.kind != RecreateKind::Skip) hs.push_back(h);
    });
    return hs;
}

// ------------------------------------------------------------------ snapshot / execute / commit
bool GraphicsExtension::snapshotCreate(TextureHandle h, CreateWork& w) {
    std::lock_guard<std::mutex> g(stateMtx_);
    TextureRec* r = textures_.get(h);
    if (!r || (r->state != ResourceState::Pending && r->state != ResourceState::Lost)) return false;
    w.h = h; w.desc = r->desc; w.pixels = r->pixels;
    return true;
}

// NO lock held: provider, asset source and backend are all external code.
GraphicsExtension::CreateOutcome GraphicsExtension::executeCreate(const CreateWork& w) {
    CreateOutcome out;
    PixelBlock blk;
    enum { None, Own, Source, Asset } src = None;
    if (w.pixels && !w.pixels->empty()) {
        blk.data = w.pixels->data(); blk.width = w.desc.width; blk.height = w.desc.height; blk.format = w.desc.format; src = Own;
    } else if (w.desc.policy.kind == RecreateKind::FromSource) {
        if (w.desc.policy.source && w.desc.policy.source->provide(blk)) src = Source;
    } else if (w.desc.policy.kind == RecreateKind::FromAsset) {
        if (assets_ && assets_->loadPixels(w.desc.policy.assetPath.c_str(), blk)) src = Asset;
    }
    if (src == None) { out.why = FailReason::SourceMissing; return out; }

    const bool dimsOk = blk.data && blk.width == w.desc.width && blk.height == w.desc.height && blk.format == w.desc.format;
    BackendResourceId n = dimsOk ? backend_.createTexture(w.desc, blk) : BackendResourceId();
    if (src == Source) w.desc.policy.source->endProvide();
    if (src == Asset) assets_->endLoad();
    if (!n.isValid()) { out.why = dimsOk ? FailReason::BackendFailed : FailReason::InvalidArgument; return out; }
    out.ok = true; out.native = n;
    return out;
}

// Re-validates the handle: it may have been destroyed (or its slot reused) while the work ran unlocked.
bool GraphicsExtension::commitCreate(TextureHandle h, const CreateOutcome& o, std::vector<EventFn>& ev, bool& orphan) {
    std::lock_guard<std::mutex> g(stateMtx_);
    TextureRec* r = textures_.get(h);
    orphan = false;
    if (!r) { orphan = o.ok; return false; }
    if (o.ok) {
        r->native = o.native; r->state = ResourceState::Ready;
    } else {
        r->native = BackendResourceId(); r->state = ResourceState::Failed;
        const FailReason why = o.why;
        ev.push_back([=](IGraphicsEvents& e) { e.onResourceFailed(h, why); });
    }
    if (r->desc.policy.kind != RecreateKind::Retained) r->pixels.reset();   // temporary copy no longer needed
    return true;
}

GraphicsExtension::Realized GraphicsExtension::realize(TextureHandle h, std::vector<EventFn>& ev) {
    CreateWork w;
    if (!snapshotCreate(h, w)) return Realized::Skipped;
    const CreateOutcome out = executeCreate(w);
    bool orphan = false;
    const bool applied = commitCreate(h, out, ev, orphan);
    if (orphan && out.native.isValid()) backend_.destroyTexture(out.native);   // destroyed while being created: no leak, no lock held
    if (!applied) return Realized::Orphaned;
    return out.ok ? Realized::Created : Realized::Failed;
}

void GraphicsExtension::drainQueue(std::vector<EventFn>& ev) {
    std::vector<Request> q;
    { std::lock_guard<std::mutex> g(stateMtx_); q.swap(queue_); }   // requests made during this drain run at the next drain
    std::vector<Request> keep;
    for (const Request& rq : q) {
        if (rq.kind == ReqKind::Create) realize(rq.handle, ev);
        else if (pins_.isPinned(rq.native)) keep.push_back(rq);   // a live plan still references it: destroy after that plan ends
        else backend_.destroyTexture(rq.native);
    }
    if (!keep.empty()) {
        std::lock_guard<std::mutex> g(stateMtx_);
        deferredByPlan_ += uint32_t(keep.size());
        queue_.insert(queue_.begin(), keep.begin(), keep.end());
    }
    drainGeoQueue(ev);
}

uint32_t GraphicsExtension::flushDestroyQueue() {
    bool re; ExecGuard guard(*this, re);
    if (re) { noteMisuse(MisuseKind::ReentrantCall); return 0; }
    std::vector<Request> q; std::vector<GeoRequest> gq;
    {
        std::lock_guard<std::mutex> g(stateMtx_);
        if (!hasContext_ || instState_.load() >= uint8_t(InstanceState::ShuttingDown)) return 0;
        q.swap(queue_); gq.swap(gqueue_);
    }
    std::vector<Request> keep; uint32_t destroyed = 0, deferred = 0;
    for (const Request& rq : q) {
        if (rq.kind == ReqKind::DestroyNative && !isReferencedNow(rq.native)) { backend_.destroyTexture(rq.native); ++destroyed; }
        else { if (rq.kind == ReqKind::DestroyNative) ++deferred; keep.push_back(rq); }
    }
    std::vector<GeoRequest> gkeep;
    for (const GeoRequest& rq : gq) {
        if (!rq.create && !isReferencedNow(rq.native)) { backend_.destroyGeometry(rq.native); ++destroyed; }
        else { if (!rq.create) ++deferred; gkeep.push_back(rq); }
    }
    if (!keep.empty() || !gkeep.empty() || deferred) {
        std::lock_guard<std::mutex> g(stateMtx_);
        deferredByPlan_ += deferred;
        queue_.insert(queue_.begin(), keep.begin(), keep.end());
        gqueue_.insert(gqueue_.begin(), gkeep.begin(), gkeep.end());
    }
    return destroyed;
}

std::vector<TextureHandle> GraphicsExtension::collectHandles(bool lostOnly, bool readyOnly) {
    std::vector<TextureHandle> hs;
    std::lock_guard<std::mutex> g(stateMtx_);
    textures_.forEach([&](TextureHandle h, TextureRec& r) {
        if (lostOnly && !(r.state == ResourceState::Lost && r.desc.policy.kind != RecreateKind::Skip)) return;
        if (readyOnly && r.state != ResourceState::Ready) return;
        hs.push_back(h);
    });
    return hs;
}

// Records the loss in extension state. The backend is notified afterwards, outside the lock.
bool GraphicsExtension::markLostState() {
    std::lock_guard<std::mutex> g(stateMtx_);
    if (!hasContext_) return false;
    textures_.forEach([](TextureHandle, TextureRec& r) {
        if (r.state == ResourceState::Ready) r.state = ResourceState::Lost;
        r.native = BackendResourceId();   // names of the dead context are forgotten, never deleted
    });
    geometries_.forEach([](GeometryHandle, GeometryRec& r) {
        if (r.state == ResourceState::Ready) r.state = ResourceState::Lost;
        r.native = BackendResourceId();
    });
    gqueue_.erase(std::remove_if(gqueue_.begin(), gqueue_.end(), [](const GeoRequest& q) { return !q.create; }), gqueue_.end());
    // pending deletes target the dead context: drop them (single linear pass; a per-item erase is quadratic on a long queue)
    queue_.erase(std::remove_if(queue_.begin(), queue_.end(), [](const Request& q) { return q.kind == ReqKind::DestroyNative; }), queue_.end());
    hasContext_ = false;
    caps_ = Caps();
    return true;
}

void GraphicsExtension::rebuildTextures(std::vector<EventFn>& ev) {
    for (TextureHandle h : collectHandles(false, true)) {
        BackendResourceId old; bool redo = false, found = false;
        {
            std::lock_guard<std::mutex> g(stateMtx_);
            TextureRec* r = textures_.get(h);
            if (r && r->state == ResourceState::Ready) {
                found = true; old = r->native; r->native = BackendResourceId(); r->state = ResourceState::Lost;
                redo = r->desc.policy.kind != RecreateKind::Skip;   // Skip textures stay Lost
            }
        }
        if (!found) continue;
        backend_.destroyTexture(old);        // context is current at a frame boundary; no lock held
        if (redo) realize(h, ev);
    }
}

// ------------------------------------------------------------------ lifecycle (GL thread)
bool GraphicsExtension::onSurfaceCreated() {
    bool re; ExecGuard guard(*this, re);
    if (re) { noteMisuse(MisuseKind::ReentrantCall); return false; }
    if (instState_.load() == uint8_t(InstanceState::Closed)) { noteMisuse(MisuseKind::LifecycleAfterShutdown); return false; }

    const uint32_t bv = backend_.planContractVersion();
    if (bv != FramePlan::kContractVersion) {            // refused before any context exists: nothing to clean up
        { std::lock_guard<std::mutex> g(stateMtx_); contractMismatch_ = true; backendPlanVersion_ = bv; }
        if (host_.log) {
            char b[128];
            std::snprintf(b, sizeof b, "graphics[%u]: backend implements FramePlan v%u, extension needs v%u: no context created", unsigned(id_), unsigned(bv), unsigned(FramePlan::kContractVersion));
            host_.log->log(LogLevel::Error, b);
        }
        return false;
    }
    { std::lock_guard<std::mutex> g(stateMtx_); backendPlanVersion_ = bv; }
    std::vector<EventFn> ev;
    frame_.store(uint8_t(FrameState::Idle));            // a new context cannot continue an old frame
    releasePlan(PlanEnd::Discarded);                                 // a sealed plan of the old context is never executed
    if (markLostState()) backend_.contextLost();        // conservative policy (U-10): every later creation is a new context

    BackendOptions opts;
    { std::lock_guard<std::mutex> g(stateMtx_);
      if (stagedBackend_) { config_.backend = *stagedBackend_; stagedBackend_.reset(); }
      opts = config_.backend; ++epoch_; }

    const int64_t t0 = nowMicros();
    Caps c;
    bool ok = false;
    if (backend_.contextCreated(opts, c)) {              // same options re-applied on every recreation (R-6)
        { std::lock_guard<std::mutex> g(stateMtx_);
          caps_ = c; caps_.ready = true; hasContext_ = true;
          if (instState_.load() == uint8_t(InstanceState::Created)) instState_.store(uint8_t(InstanceState::Running)); }
        uint32_t recreated = 0, failed = 0;
        for (TextureHandle h : collectHandles(true, false)) {   // synchronous, index order (U-2)
            const Realized r = realize(h, ev);
            if (r == Realized::Created) ++recreated; else if (r == Realized::Failed) ++failed;
        }
        for (GeometryHandle h : collectGeoHandles()) {          // geometry after textures, index order (U-2)
            const Realized r = realizeGeo(h, ev);
            if (r == Realized::Created) ++recreated; else if (r == Realized::Failed) ++failed;
        }
        drainQueue(ev);                                   // creations queued before/while the context was away, FIFO (also drains geometry)
        const int64_t us = nowMicros() - t0;
        uint32_t e; bool first;
        { std::lock_guard<std::mutex> g(stateMtx_); lastRecreateMicros_ = us; e = epoch_; first = !everCreated_; everCreated_ = true; }
        if (!first) ev.push_back([=](IGraphicsEvents& l) { l.onContextRecreated(e, us, recreated, failed); });
        ok = true;
    }
    dispatch(ev);
    if (host_.log) {
        char b[96];
        std::snprintf(b, sizeof b, "graphics[%u]: %s", unsigned(id_), ok ? "context created" : "context creation failed");
        hostLog(ok ? LogLevel::Info : LogLevel::Warn, b);
    }
    return ok;
}

void GraphicsExtension::onContextLost() {
    bool re; ExecGuard guard(*this, re);
    if (re) { noteMisuse(MisuseKind::ReentrantCall); return; }
    if (instState_.load() == uint8_t(InstanceState::Closed)) return;   // benign: hosts may report loss during teardown
    frame_.store(uint8_t(FrameState::Idle));                          // no GL: the frame is simply abandoned
    releasePlan(PlanEnd::Discarded);
    discardStagedStreams();
    if (markLostState()) backend_.contextLost();
}

void GraphicsExtension::onShutdown(bool contextCurrent) {
    bool re; ExecGuard guard(*this, re);
    if (re) { noteMisuse(MisuseKind::ReentrantCall); return; }

    // 1. Under the state lock: decide, remove every record, collect what must be released. No callback here.
    std::vector<BackendResourceId> natives, geoNatives;
    bool release = false, needLost = false;
    const FrameState fs = FrameState(frame_.load());
    {
        std::lock_guard<std::mutex> g(stateMtx_);
        ++shutdownCalls_;
        if (instState_.load() == uint8_t(InstanceState::Closed)) { ++shutdownRepeats_; return; }   // idempotent
        instState_.store(uint8_t(InstanceState::ShuttingDown));   // creation now fails with InstanceClosed
        release = contextCurrent && hasContext_;                  // never trust the flag without an attached context
        needLost = !contextCurrent && hasContext_;
        for (const Request& rq : queue_) if (rq.kind == ReqKind::DestroyNative && release) natives.push_back(rq.native);
        queue_.clear();                                           // pending creations are dropped
        for (const GeoRequest& rq : gqueue_) if (!rq.create && release) geoNatives.push_back(rq.native);
        gqueue_.clear();
        std::vector<GeometryHandle> gs;
        geometries_.forEach([&](GeometryHandle h, GeometryRec&) { gs.push_back(h); });
        for (GeometryHandle h : gs) {
            GeometryRec rec;
            geometries_.release(h, &rec);
            if (release && rec.native.isValid()) geoNatives.push_back(rec.native);
        }
        retainedGeoBytes_ = 0;
        std::vector<TextureHandle> hs;
        textures_.forEach([&](TextureHandle h, TextureRec&) { hs.push_back(h); });
        for (TextureHandle h : hs) {                              // index order; every old handle becomes stale
            TextureRec rec;
            textures_.release(h, &rec);
            if (release && rec.native.isValid()) natives.push_back(rec.native);
        }
        retainedBytes_ = 0; hasContext_ = false; caps_ = Caps(); stagedExt_.reset(); stagedBackend_.reset();
    }
    frame_.store(uint8_t(FrameState::Idle));
    releasePlan(PlanEnd::Discarded);                                       // an unexecuted plan is discarded, never executed
    discardStagedStreams();

    // 2. No state lock held: backend work only. The extension never touches GL; the backend executes destruction.
    if (release) {
        if (fs == FrameState::UiOpen) backend_.endPass(PassKind::Ui);
        if (fs == FrameState::UiOpen || fs == FrameState::FrameOpen) backend_.endFrame();
        for (BackendResourceId n : natives) backend_.destroyTexture(n);
        for (BackendResourceId n : geoNatives) backend_.destroyGeometry(n);
    } else if (needLost) {
        backend_.contextLost();                                   // no destruction calls; backend follows its own cleanup policy
    }

    // 3. Publish the terminal state.
    { std::lock_guard<std::mutex> g(stateMtx_); nativesReleased_ += uint32_t(natives.size() + geoNatives.size()); instState_.store(uint8_t(InstanceState::Closed)); }
    if (host_.log) {
        char b[96];
        std::snprintf(b, sizeof b, "graphics[%u]: shutdown, %u native objects released", unsigned(id_), unsigned(natives.size() + geoNatives.size()));
        hostLog(LogLevel::Info, b);
    }
}

// ------------------------------------------------------------------ settings
void GraphicsExtension::setExtensionSettings(const ExtensionSettings& s) {
    std::lock_guard<std::mutex> g(stateMtx_);
    if (instState_.load() == uint8_t(InstanceState::Closed)) return;
    stagedExt_ = s;
}
void GraphicsExtension::reconfigureBackend(const BackendOptions& o) {
    std::lock_guard<std::mutex> g(stateMtx_);
    if (instState_.load() == uint8_t(InstanceState::Closed)) return;
    stagedBackend_ = o;
}
ExtensionSettings GraphicsExtension::extensionSettings() const { std::lock_guard<std::mutex> g(stateMtx_); return config_.extension; }
BackendOptions GraphicsExtension::backendOptions() const       { std::lock_guard<std::mutex> g(stateMtx_); return config_.backend; }

// ------------------------------------------------------------------ frame state machine (GL thread)
bool GraphicsExtension::admitFrameOp(FrameOp op, FrameTransition& t) {
    if (instState_.load() == uint8_t(InstanceState::Closed)) {
        if (op != FrameOp::AbortFrame) noteMisuse(MisuseKind::FrameCallAfterShutdown);
        return false;
    }
    t = frameTransition(FrameState(frame_.load()), op);
    if (!t.allowed) { if (t.misuse != MisuseKind::None) noteMisuse(t.misuse); return false; }
    return true;
}

bool GraphicsExtension::beginFrame(uint32_t width, uint32_t height) {
    bool re; ExecGuard guard(*this, re);
    if (re) { noteMisuse(MisuseKind::ReentrantCall); return false; }
    FrameTransition t;
    if (!admitFrameOp(FrameOp::BeginFrame, t)) return false;

    std::vector<EventFn> ev;
    bool ctx; bool doReconf = false; BackendOptions reconf;
    {
        std::lock_guard<std::mutex> g(stateMtx_);
        ctx = hasContext_;
        if (!ctx) ++framesSkippedNoContext_;
        else {
            if (stagedExt_) { config_.extension = *stagedExt_; stagedExt_.reset(); }
            if (stagedBackend_) {
                if (*stagedBackend_ != config_.backend) { reconf = *stagedBackend_; doReconf = true; }
                stagedBackend_.reset();
            }
        }
    }
    if (!ctx) return false;            // not a misuse: the host simply has no context right now

    if (doReconf) {
        const uint32_t eff = backend_.reconfigure(reconf);           // frame boundary, context current, no lock held
        { std::lock_guard<std::mutex> g(stateMtx_); config_.backend = reconf; }
        if (eff & kEffectTextures) rebuildTextures(ev);
    }
    drainQueue(ev);
    backend_.beginFrame(width, height);
    { std::lock_guard<std::mutex> g(stateMtx_);
      ++frameIndex_;
      frameSnap_ = FrameSnap{width, height, frameIndex_, epoch_, config_.extension.resolutionScale}; }
    frameRefs_.clear();   // snapshot: later settings apply to the next frame
    haveSubmission_ = false; stagedHasEnv_ = false; stagedHasPost_ = false; stagedPasses_.clear(); stagedDraws_.clear(); stagedTransforms_.clear(); stagedPalette_.clear();
    stagedStreams_.clear(); stagedStreamData_.clear();
    frame_.store(uint8_t(t.next));
    dispatch(ev);
    return true;
}

bool GraphicsExtension::renderScene(const SceneSubmission& s) {
    bool re; ExecGuard guard(*this, re);
    if (re) { noteMisuse(MisuseKind::ReentrantCall); return false; }
    FrameTransition t;
    if (!admitFrameOp(FrameOp::RenderScene, t)) return false;

    std::vector<BackendDrawItem> items;
    uint32_t wrongInstance = 0;
    {
        std::lock_guard<std::mutex> g(stateMtx_);
        items.reserve(s.items.size());
        for (const DrawItem& d : s.items) {
            if (!d.texture.valid()) { items.push_back({BackendResourceId()}); continue; }   // untextured item
            const HandleCheck c = textures_.check(d.texture);
            if (c != HandleCheck::Ok) {
                if (c == HandleCheck::WrongInstance) { ++crossInstance_; ++wrongInstance; } else ++rejectedHandles_;
                continue;
            }
            const TextureRec* r = textures_.get(d.texture);
            if (r->state != ResourceState::Ready) { ++skippedDraws_; continue; }
            items.push_back({r->native});
            frameRefs_.push_back(r->native);   // the sealed plan will pin it
        }
    }
    for (uint32_t i = 0; i < wrongInstance; ++i) invariant("handle used with a graphics instance that did not mint it");
    const uint32_t n = uint32_t(items.size());
    if (s.shadows) { backend_.beginPass(PassKind::Shadow); backend_.drawBatch(PassKind::Shadow, items.data(), n); backend_.endPass(PassKind::Shadow); }
    backend_.beginPass(PassKind::Scene); backend_.drawBatch(PassKind::Scene, items.data(), n); backend_.endPass(PassKind::Scene);
    if (s.post) { backend_.beginPass(PassKind::Post); backend_.endPass(PassKind::Post); }
    return true;
}

bool GraphicsExtension::isReferencedNow(BackendResourceId id) const {
    if (pins_.isPinned(id)) return true;
    return std::find(frameRefs_.begin(), frameRefs_.end(), id) != frameRefs_.end();   // staged by submitPlan/renderScene, not pinned until sealed
}

// Finite tests use allFiniteBits (bit test through a pointer): arithmetic tests are removed by -ffast-math (buildA7.sh flags).
static bool allFiniteF(const float* p, size_t n) { return allFiniteBits(p, n); }

// Stage 9.3a: the scene environment must be finite and within the ranges the shaders assume. Plain value checks (no state).
static bool envFinite(const SceneEnv& e) {
    const float* a[] = {e.viewProj, e.cameraPosition, e.sunDirection, e.sunColor, e.ambientColor, e.groundTint, e.fogColor, e.texLod, e.pbr, e.shadow.centre, e.sky.viewProj};
    const size_t n[] = {16, 3, 3, 3, 3, 3, 3, 3, 3, 3, 16};
    for (size_t i = 0; i < sizeof a / sizeof a[0]; ++i) if (!allFiniteF(a[i], n[i])) return false;
    const float sc[] = {e.hemiStrength, e.wrap, e.exposure, e.invGamma, e.fogDensity, e.shadow.range, e.shadow.strength, e.shadow.ambient, e.shadow.pcfRadius, e.sky.haze, e.sky.sunSize, e.sky.sunGlow};
    if (!allFiniteF(sc, sizeof sc / sizeof sc[0])) return false;
    for (const PointLightEnv& p : e.point) {
        const float pv[] = {p.position[0], p.position[1], p.position[2], p.color[0], p.color[1], p.color[2], p.intensity, p.radius};
        if (!allFiniteF(pv, sizeof pv / sizeof pv[0])) return false;
    }
    for (const ShadowCascadeEnv& c : e.shadow.cascade) {
        if (!allFiniteF(c.lightViewProj, 16)) return false;
        const float cv[] = {c.bias, c.texel};
        if (!allFiniteF(cv, 2)) return false;
    }
    return true;
}
// v9: the post-effect settings: finite, non-negative effect strengths, scene scale in [0.4, 1] (a value outside is REJECTED, never clamped).
static bool postEnvValid(const PostEnv& p) {
    const float a[] = {p.bloomIntensity, p.bloomThreshold, p.bloomSoftKnee, p.bloomRadius, p.vignette, p.chromatic, p.grain, p.sharpen, p.sceneScale, p.time};
    if (!allFiniteF(a, sizeof a / sizeof a[0])) return false;
    return p.bloom <= 1 && p.bloomIntensity >= 0.0f && p.bloomThreshold >= 0.0f && p.bloomSoftKnee >= 0.0f && p.bloomRadius >= 0.0f && p.vignette >= 0.0f
        && p.chromatic >= 0.0f && p.grain >= 0.0f && p.sharpen >= 0.0f && p.sceneScale >= 0.4f && p.sceneScale <= 1.0f;
}

static bool envValid(const SceneEnv& e) {
    if (!envFinite(e)) return false;
    const float len2 = e.sunDirection[0] * e.sunDirection[0] + e.sunDirection[1] * e.sunDirection[1] + e.sunDirection[2] * e.sunDirection[2];
    if (len2 < 0.998f || len2 > 1.002f) return false;                      // unit vector toward the sun
    if (e.exposure < 0.0f || !(e.invGamma > 0.0f) || e.fogDensity < 0.0f) return false;
    for (const PointLightEnv& p : e.point) if (p.intensity < 0.0f || !(p.radius > 0.0f)) return false;
    if (e.sky.haze < 0.0f || e.sky.haze > 1.0f || e.sky.sunSize < -1.0f || e.sky.sunSize > 1.0f || e.sky.sunGlow < 0.0f) return false;   // v7 (finite: envFinite)
    if (e.shadow.enabled > 1) return false;
    if (e.shadow.enabled) {
        const ShadowEnv& s = e.shadow;
        if (s.range < 0.0f || s.pcfRadius < 0.0f || s.strength < 0.0f || s.strength > 1.0f || s.ambient < 0.0f || s.ambient > 1.0f) return false;
        if (!s.cascade[0].active) return false;                             // the near map is always present when shadows are on
        for (const ShadowCascadeEnv& c : s.cascade) {
            if (c.active > 1) return false;
            if (c.active && (c.mapSize < 1 || c.mapSize > kShadowMaxMapSize || !(c.texel > 0.0f))) return false;
        }
    }
    return true;
}

bool GraphicsExtension::submitPlan(const PlanSubmission& s) {
    bool re; ExecGuard guard(*this, re);
    if (re) { noteMisuse(MisuseKind::ReentrantCall); return false; }
    FrameTransition t;
    if (!admitFrameOp(FrameOp::RenderScene, t)) return false;   // same legality as renderScene: FrameOpen only; misuse counted there

    // Whole-submission limits and shape: a violation rejects the call before anything is staged (C5: atomic).
    bool shapeOk = s.passCount <= kSubmitMaxPasses && s.transformCount <= kSubmitMaxTransforms && s.paletteVecs <= kSubmitMaxPaletteVecs
                && (s.passCount == 0 || s.passes) && (s.transformCount == 0 || s.transforms) && (s.paletteVecs == 0 || s.palette);
    for (uint32_t i = 0; shapeOk && i < s.passCount; ++i) {
        const SubmittedPass& p = s.passes[i];
        shapeOk = (p.kind == PassKind::Shadow || p.kind == PassKind::Scene || p.kind == PassKind::Sky || p.kind == PassKind::Post) && p.drawCount <= kSubmitMaxDrawsPerPass && (p.drawCount == 0 || p.draws);
    }
    RejectReason callReason = RejectReason::None; uint32_t callPass = 0xFFFFFFFFu, callItem = 0xFFFFFFFFu;   // v8: the named reason of a call-level rejection
    // Stage 9.3a: environment and cascade rules. A violation rejects the whole call (the frame then simply has no scene work).
    if (shapeOk && s.env && !envValid(*s.env)) shapeOk = false;
    bool cascadeSeen[kShadowCascades] = {false, false, false};
    if (shapeOk && s.post && !postEnvValid(*s.post)) { shapeOk = false; callReason = RejectReason::PostEnvInvalid; }
    uint32_t postPasses = 0;
    for (uint32_t i = 0; shapeOk && i < s.passCount; ++i) if (s.passes[i].kind == PassKind::Post) {
        ++postPasses;
        if (s.passes[i].drawCount != 0 || s.passes[i].cascade != 0 || i + 1 != s.passCount || postPasses > 1) { shapeOk = false; callReason = RejectReason::PostPassInvalid; callPass = i; }   // no draws, last, at most one
        else if (!s.post) { shapeOk = false; callReason = RejectReason::PostEnvMissing; callPass = i; }
    }
    bool skySeen = false;   // v7: at most one Sky pass per submission
    for (uint32_t i = 0; shapeOk && i < s.passCount; ++i) {
        const SubmittedPass& p = s.passes[i];
        const bool envMissing = p.drawCount > 0 && !s.env;   // v8: reported by name; the existing rule (the whole call is refused) is unchanged
        if (p.kind == PassKind::Post) continue;   // checked above
        if (p.kind == PassKind::Scene) {
            if (p.cascade != 0) shapeOk = false;
            else if (envMissing) { shapeOk = false; callReason = RejectReason::EnvMissing; callPass = i; }
        } else if (p.kind == PassKind::Sky) {
            if (p.cascade != 0 || skySeen) shapeOk = false;
            else if (envMissing) { shapeOk = false; callReason = RejectReason::EnvMissing; callPass = i; }
            skySeen = true;
        } else {   // Shadow
            if (p.cascade >= kShadowCascades || cascadeSeen[p.cascade]) { shapeOk = false; continue; }
            cascadeSeen[p.cascade] = true;
            if (envMissing) { shapeOk = false; callReason = RejectReason::EnvMissing; callPass = i; }
            else if (p.drawCount > 0 && (!s.env->shadow.enabled || !s.env->shadow.cascade[p.cascade].active)) shapeOk = false;
        }
    }
    // v8: the stream table. Limits are cumulative over the frame (reset at beginFrame); the per-stream maximum equals the per-frame byte limit.
    uint32_t maxStreams, maxStreamBytes;
    { std::lock_guard<std::mutex> g(stateMtx_); maxStreams = config_.extension.maxStreamsPerFrame; maxStreamBytes = config_.extension.maxStreamBytesPerFrame; }
    if (shapeOk && s.streamCount > 0 && !s.streams) shapeOk = false;
    if (shapeOk && s.streamCount > 0 && !haveSubmission_) {
        if (uint64_t(stagedStreams_.size()) + s.streamCount > maxStreams) { shapeOk = false; callReason = RejectReason::StreamCountExceeded; }
        else {
            uint64_t total = stagedStreamData_.size();
            for (uint32_t i = 0; shapeOk && i < s.streamCount; ++i) {
                const StreamBlock& b = s.streams[i];
                const uint32_t stride = geometryVertexBytes(b.layout);
                RejectReason r = RejectReason::None;
                if (stride == 0) r = RejectReason::StreamBadLayout;
                else if (b.bytes > 0 && !b.data) r = RejectReason::StreamNullData;
                else if (b.bytes % stride != 0) r = RejectReason::StreamBadStride;
                else if (b.bytes > maxStreamBytes || total + b.bytes > maxStreamBytes) r = RejectReason::StreamBytesExceeded;
                if (r != RejectReason::None) { shapeOk = false; callReason = r; callItem = i; }
                total += b.bytes;
            }
        }
    }
    if (!shapeOk || haveSubmission_) {   // a second accepted call in one frame is refused too (v7 rule, unchanged)
        std::lock_guard<std::mutex> g(stateMtx_);
        ++submitsRejected_;
        if (callReason != RejectReason::None && !haveSubmission_) noteRejectLocked(callReason, RejectScope::Call, callPass, callItem);
        return false;
    }

    // Per-element finiteness of the tables: a NaN matrix must never reach a backend.
    std::vector<uint8_t> trOk(s.transformCount), palOk;   // palette checked per referenced range below (vec4 granularity)
    for (uint32_t i = 0; i < s.transformCount; ++i) trOk[i] = allFiniteF(s.transforms + size_t(i) * 16, 16) ? 1 : 0;
    palOk.assign(s.paletteVecs, 1);
    for (uint32_t i = 0; i < s.paletteVecs; ++i) palOk[i] = allFiniteF(s.palette + size_t(i) * 4, 4) ? 1 : 0;

    const uint32_t streamBase = uint32_t(stagedStreams_.size());
    std::vector<StagedPass> sp; std::vector<DrawCmd> sd; std::vector<BackendResourceId> refs;
    uint32_t submitted = 0, accepted = 0, dHandle = 0, dState = 0, dRange = 0, dData = 0, wrongInstance = 0, crossInst = 0, rejHandles = 0, skipped = 0;
    {
        std::lock_guard<std::mutex> g(stateMtx_);
        for (uint32_t pi = 0; pi < s.passCount; ++pi) {
            const SubmittedPass& p = s.passes[pi];
            StagedPass st{p.kind, uint32_t(sd.size()), 0, p.kind == PassKind::Shadow ? p.cascade : uint8_t(0)};
            for (uint32_t di = 0; di < p.drawCount; ++di) {
                const SubmittedDraw& d = p.draws[di]; ++submitted;
                auto rej = [&](RejectReason r) { noteRejectLocked(r, RejectScope::Draw, pi, di); };
                const bool isStream = d.stream >= 0;
                // v8 structural fields first (cheap, independent of any resource)
                if (d.stream < -1 || (isStream && uint32_t(d.stream) >= s.streamCount)) { rej(RejectReason::StreamIndexInvalid); continue; }
                if (isStream && d.geometry.valid()) { rej(RejectReason::StreamAndGeometry); continue; }
                // v10: the instancing fields (structural, before any resource): the instance stream must be an Inst6 stream of this call, the count within it and the limit
                const bool isInst = d.instanceStream >= 0;
                if (d.instanceStream < -1 || (isInst && (uint32_t(d.instanceStream) >= s.streamCount || s.streams[d.instanceStream].layout != GeometryLayout::Inst6))) { rej(RejectReason::InstanceStreamInvalid); continue; }
                if (!isInst && d.instanceCount != 1) { rej(RejectReason::InstanceCountInvalid); continue; }
                if (isInst && (d.instanceCount == 0 || d.instanceCount > kMaxInstancesPerDraw || d.instanceCount > s.streams[d.instanceStream].bytes / geometryVertexBytes(GeometryLayout::Inst6))) { rej(RejectReason::InstanceCountInvalid); continue; }
                if (d.pipeline > uint8_t(DrawPipeline::Flat)) { rej(RejectReason::PipelineInvalid); continue; }
                if (d.topology > uint8_t(DrawTopology::Lines)) { rej(RejectReason::TopologyInvalid); continue; }
                if (d.blend > uint8_t(DrawBlend::Additive)) { rej(RejectReason::BlendInvalid); continue; }
                if ((d.depth & ~kDepthBitsAll) != 0) { rej(RejectReason::DepthBitsInvalid); continue; }
                // Source resolution: a geometry handle (v7 rules, counters unchanged) or a stream of this call.
                const GeometryRec* gr = nullptr;
                GeometryLayout layout = GeometryLayout::PosNormalUv8; uint64_t sourceVertices = 0;
                if (!isStream) {
                    const HandleCheck gc = geometries_.check(d.geometry);
                    if (gc != HandleCheck::Ok) { if (gc == HandleCheck::WrongInstance) { ++crossInst; ++wrongInstance; } else ++rejHandles; ++dHandle; rej(RejectReason::ResourceInvalid); continue; }
                    gr = geometries_.get(d.geometry);
                    if (gr->state != ResourceState::Ready) { ++skipped; ++dState; rej(RejectReason::ResourceInvalid); continue; }
                    layout = gr->desc.layout; sourceVertices = gr->desc.vertexCount;
                } else {
                    const StreamBlock& b = s.streams[d.stream];
                    layout = b.layout; sourceVertices = b.bytes / geometryVertexBytes(b.layout);
                }
                BackendResourceId tex;
                if (d.texture.valid()) {
                    const HandleCheck tc = textures_.check(d.texture);
                    if (tc != HandleCheck::Ok) { if (tc == HandleCheck::WrongInstance) { ++crossInst; ++wrongInstance; } else ++rejHandles; ++dHandle; rej(RejectReason::ResourceInvalid); continue; }
                    const TextureRec* tr = textures_.get(d.texture);
                    if (tr->state != ResourceState::Ready) { ++skipped; ++dState; rej(RejectReason::ResourceInvalid); continue; }
                    tex = tr->native;
                }
                // v8 colour and combination rules (the tables of the contract). Flat carries a colour; every other pipeline the default.
                const DrawPipeline pipe = DrawPipeline(d.pipeline);
                if (!allFiniteF(d.color, 4) || (pipe != DrawPipeline::Flat && !drawColorIsDefault(d.color))) { rej(RejectReason::ColorInvalid); continue; }
                const bool existingLayout = layout == GeometryLayout::PosNormalUv8 || layout == GeometryLayout::PosNormalUv8Skin8;
                const bool defaultState = d.topology == uint8_t(DrawTopology::Triangles) && d.blend == uint8_t(DrawBlend::Opaque) && d.depth == kDepthDefault;
                bool combo;
                if (p.kind != PassKind::Scene) combo = pipe == DrawPipeline::Lit && !isStream && defaultState && existingLayout;   // Shadow and Sky: Lit geometry draws only
                else if (pipe == DrawPipeline::Lit) combo = defaultState && existingLayout;
                else if (pipe == DrawPipeline::Unlit)
                    combo = d.topology == uint8_t(DrawTopology::Triangles) && layout == GeometryLayout::PosUvColor9 && (d.blend == uint8_t(DrawBlend::Alpha) || d.blend == uint8_t(DrawBlend::Additive))
                         && d.flags == 0 && d.modelIndex == -1 && d.paletteOffset == -1 && d.paletteVecs == 0;
                else
                    combo = d.topology == uint8_t(DrawTopology::Lines) && layout == GeometryLayout::Pos3 && d.blend == uint8_t(DrawBlend::Opaque)
                         && d.flags == 0 && d.modelIndex == -1 && d.paletteOffset == -1 && d.paletteVecs == 0 && !d.texture.valid();
                if (combo && isInst)   // v10: an instanced draw is a Scene-pass Lit draw of retained mesh geometry, world-space (no model matrix, no skin), alpha-test the only material flag
                    combo = p.kind == PassKind::Scene && pipe == DrawPipeline::Lit && !isStream && layout == GeometryLayout::PosNormalUv8 && (d.flags & ~uint16_t(kMatAlphaTest | kMatDoubleSided)) == 0
                         && d.modelIndex == -1 && d.paletteOffset == -1 && d.paletteVecs == 0;
                if (!combo) { rej(RejectReason::CombinationNotAllowed); continue; }
                // Vertex count (one rule for every layer) and range. Geometry draws keep the v7 counter; stream draws add their named range reason.
                if (!drawVertexCountValid(DrawTopology(d.topology), d.vertexCount)) { ++dRange; rej(RejectReason::VertexCountMultiple); continue; }
                if (uint64_t(d.firstVertex) + d.vertexCount > sourceVertices) { ++dRange; if (isStream) rej(RejectReason::StreamRangeInvalid); continue; }
                if (isStream && uint64_t(d.firstVertex) + d.vertexCount > 0xFFFFFFFFull) { ++dRange; rej(RejectReason::StreamRangeInvalid); continue; }
                const bool skinned = (d.flags & kMatSkinned) != 0;
                if ((d.flags & ~uint16_t(kMatAlphaTest | kMatSkinned | kMatPhaseAlpha | (isInst ? uint16_t(kMatDoubleSided) : uint16_t(0)))) != 0) { ++dData; continue; }
                if (p.kind == PassKind::Sky && (d.flags != 0 || d.modelIndex != -1)) { ++dData; continue; }   // v7: a sky draw is a plain dome draw: no flags, no model matrix (alpha cut checked after the finite test below)
                if (!allFiniteF(&d.alphaCut, 1) || d.alphaCut < 0.0f || d.alphaCut > 1.0f) { ++dData; continue; }   // v5: finite first (a bit test: NaN comparisons are not reliable under -ffast-math)
                if (p.kind == PassKind::Sky && d.alphaCut > 0.0f) { ++dData; continue; }   // v7 (finite here)
                if (d.modelIndex < -1 || (d.modelIndex >= 0 && (uint32_t(d.modelIndex) >= s.transformCount || !trOk[uint32_t(d.modelIndex)]))) { ++dData; continue; }
                if (skinned) {
                    if (d.paletteOffset < 0 || d.paletteVecs == 0 || uint64_t(d.paletteOffset) + d.paletteVecs > s.paletteVecs) { ++dData; continue; }
                    if (layout != GeometryLayout::PosNormalUv8Skin8 || d.paletteVecs % 3 != 0 || d.paletteVecs > kMaxBoneVecs) { ++dData; continue; }   // v6
                    bool fin = true; for (uint32_t k = 0; fin && k < d.paletteVecs; ++k) fin = palOk[uint32_t(d.paletteOffset) + k] != 0;
                    if (!fin) { ++dData; continue; }
                } else if (d.paletteOffset != -1 || d.paletteVecs != 0) { ++dData; continue; }
                DrawCmd c; if (gr) c.geometry = gr->native; c.material.texture = tex; c.material.flags = d.flags;
                c.firstVertex = d.firstVertex; c.vertexCount = d.vertexCount; c.instanceCount = d.instanceCount; c.instanceStream = isInst ? int32_t(streamBase + uint32_t(d.instanceStream)) : -1;
                c.modelIndex = d.modelIndex; c.paletteOffset = d.paletteOffset; c.paletteVecs = d.paletteVecs; c.sortKey = d.sortKey; c.alphaCut = d.alphaCut;
                c.pipeline = d.pipeline; c.topology = d.topology; c.blend = d.blend; c.depth = d.depth;
                std::memcpy(c.color, d.color, sizeof c.color); c.streamIndex = isStream ? int32_t(streamBase + uint32_t(d.stream)) : -1;
                sd.push_back(c); ++st.count; ++accepted;
                if (gr) refs.push_back(gr->native);
                if (tex.isValid()) refs.push_back(tex);
            }
            sp.push_back(st);
        }
        ++submitsAccepted_; drawsSubmitted_ += submitted; drawsAccepted_ += accepted;
        dropHandle_ += dHandle; dropState_ += dState; dropRange_ += dRange; dropData_ += dData;
        crossInstance_ += crossInst; rejectedHandles_ += rejHandles; skippedDraws_ += skipped;
        streamsAccepted_ += s.streamCount; for (uint32_t i = 0; i < s.streamCount; ++i) streamBytesAccepted_ += s.streams[i].bytes;
    }
    for (uint32_t i = 0; i < wrongInstance; ++i) invariant("handle used with a graphics instance that did not mint it");   // no lock held
    stagedPasses_.swap(sp); stagedDraws_.swap(sd);
    stagedTransforms_.assign(s.transforms, s.transforms + size_t(s.transformCount) * 16);
    stagedPalette_.assign(s.palette, s.palette + size_t(s.paletteVecs) * 4);
    for (uint32_t i = 0; i < s.streamCount; ++i) {   // v8 (C1): the extension owns a copy of every stream from here on
        const StreamBlock& b = s.streams[i];
        StreamPlan sp2; sp2.offset = uint32_t(stagedStreamData_.size()); sp2.bytes = b.bytes; sp2.layout = b.layout;
        if (b.bytes) { const uint8_t* src = static_cast<const uint8_t*>(b.data); stagedStreamData_.insert(stagedStreamData_.end(), src, src + b.bytes); }
        stagedStreams_.push_back(sp2);
    }
    stagedHasEnv_ = s.env != nullptr; if (s.env) stagedEnv_ = *s.env;
    stagedHasPost_ = s.post != nullptr; if (s.post) stagedPost_ = *s.post;
    frameRefs_.insert(frameRefs_.end(), refs.begin(), refs.end());   // the sealed plan pins them
    haveSubmission_ = true;
    return true;
}

bool GraphicsExtension::beginUi() {
    bool re; ExecGuard guard(*this, re);
    if (re) { noteMisuse(MisuseKind::ReentrantCall); return false; }
    FrameTransition t;
    if (!admitFrameOp(FrameOp::BeginUi, t)) return false;
    backend_.beginPass(PassKind::Ui);
    frame_.store(uint8_t(t.next));
    return true;
}

bool GraphicsExtension::submitUiSegment(const UiSegment& seg) {
    bool re; ExecGuard guard(*this, re);
    if (re) { noteMisuse(MisuseKind::ReentrantCall); return false; }
    FrameTransition t;
    if (!admitFrameOp(FrameOp::SubmitUi, t)) return false;
    if (!uiSegmentWellFormed(seg)) { invariant("malformed UI segment refused: its data would be read out of bounds"); return false; }   // nothing reaches the backend
    { std::lock_guard<std::mutex> g(stateMtx_); ++uiSegments_; }
    backend_.drawUi(seg);
    return true;
}

UiTexResolve GraphicsExtension::resolveUiTexture(TextureHandle h, BackendResourceId& native) {
    native = BackendResourceId();
    bool re; ExecGuard guard(*this, re);
    if (re) { noteMisuse(MisuseKind::ReentrantCall); return UiTexResolve::Rejected; }
    if (!h.valid()) return UiTexResolve::Untextured;
    bool wrongInstance = false;
    UiTexResolve out = UiTexResolve::Rejected;
    {
        std::lock_guard<std::mutex> g(stateMtx_);
        const HandleCheck c = textures_.check(h);
        if (c != HandleCheck::Ok) { if (c == HandleCheck::WrongInstance) { ++crossInstance_; wrongInstance = true; } else ++rejectedHandles_; }
        else {
            const TextureRec* r = textures_.get(h);
            if (r->state != ResourceState::Ready) ++skippedDraws_;
            else { native = r->native; out = UiTexResolve::Ok; }
        }
    }
    if (wrongInstance) invariant("handle used with a graphics instance that did not mint it");
    if (out == UiTexResolve::Ok) {
        const FrameState fs = FrameState(frame_.load());
        if (fs == FrameState::FrameOpen || fs == FrameState::UiOpen) frameRefs_.push_back(native);   // the sealed plan will pin it
    }
    return out;
}

bool GraphicsExtension::endUi() {
    bool re; ExecGuard guard(*this, re);
    if (re) { noteMisuse(MisuseKind::ReentrantCall); return false; }
    FrameTransition t;
    if (!admitFrameOp(FrameOp::EndUi, t)) return false;
    backend_.endPass(PassKind::Ui);
    frame_.store(uint8_t(t.next));
    return true;
}

bool GraphicsExtension::endFrame() {
    bool re; ExecGuard guard(*this, re);
    if (re) { noteMisuse(MisuseKind::ReentrantCall); return false; }
    FrameTransition t;
    if (!admitFrameOp(FrameOp::EndFrame, t)) return false;
    backend_.endFrame();
    sealPlan();
    frame_.store(uint8_t(t.next));
    return true;
}

// May block on the GPU (swap/sync). It holds only execMtx_, so resource requests from other threads are never stalled (U-11).
bool GraphicsExtension::finishFrame() {
    bool re; ExecGuard guard(*this, re);
    if (re) { noteMisuse(MisuseKind::ReentrantCall); return false; }
    FrameTransition t;
    if (!admitFrameOp(FrameOp::FinishFrame, t)) return false;
    if (plan_) {                                                  // Inline: CPU consumption only; the plan dies when execute leaves
        PlanGuard pg(*this);
        backend_.execute(*plan_);
        pg.executed = true;
    }                                                             // plan memory released here, BEFORE backend finishFrame (present/sync)
    backend_.finishFrame();
    frame_.store(uint8_t(t.next));
    return true;
}

bool GraphicsExtension::abortFrame() {
    bool re; ExecGuard guard(*this, re);
    if (re) { noteMisuse(MisuseKind::ReentrantCall); return false; }
    FrameTransition t;
    if (!admitFrameOp(FrameOp::AbortFrame, t)) return false;     // Idle / Closed: benign no-op
    const FrameState fs = FrameState(frame_.load());
    bool ctx;
    { std::lock_guard<std::mutex> g(stateMtx_); ctx = hasContext_; ++framesAborted_; }
    if (ctx) {
        if (fs == FrameState::UiOpen) backend_.endPass(PassKind::Ui);
        if (fs == FrameState::UiOpen || fs == FrameState::FrameOpen) backend_.endFrame();
    }
    releasePlan(PlanEnd::Discarded);
    discardStagedStreams();
    frame_.store(uint8_t(t.next));
    if (fs == FrameState::Failed) hostLog(LogLevel::Info, "graphics: recovered from a failed frame plan (abortFrame)");
    return true;
}

// ------------------------------------------------------------------ diagnostics (any thread)
GraphicsStats GraphicsExtension::stats() const {
    std::lock_guard<std::mutex> g(stateMtx_);
    GraphicsStats s;
    s.retainedBytes = retainedBytes_; s.budgetBytes = config_.retainedTextureBudgetBytes;
    s.rejectedBudget = rejectedBudget_; s.rejectedHandles = rejectedHandles_; s.crossInstanceRejects = crossInstance_;
    s.skippedDraws = skippedDraws_; s.contextEpoch = epoch_;
    s.liveTextures = uint32_t(textures_.liveCount()); s.retiredSlots = uint32_t(textures_.retiredCount());
    s.submitsAccepted = submitsAccepted_; s.submitsRejected = submitsRejected_; s.drawsSubmitted = drawsSubmitted_; s.drawsAccepted = drawsAccepted_;
    s.drawsDroppedHandle = dropHandle_; s.drawsDroppedState = dropState_; s.drawsDroppedRange = dropRange_; s.drawsDroppedData = dropData_;
    s.retainedGeometryBytes = retainedGeoBytes_; s.geometryBudgetBytes = config_.retainedGeometryBudgetBytes; s.rejectedGeometryBudget = rejectedGeoBudget_;
    s.liveGeometries = uint32_t(geometries_.liveCount()); s.queuedGeometryRequests = uint32_t(gqueue_.size());
    s.queuedRequests = uint32_t(queue_.size()); s.uiSegments = uiSegments_; s.lastRecreateMicros = lastRecreateMicros_;
    s.instance = id_; s.instanceState = InstanceState(instState_.load()); s.frameState = FrameState(frame_.load());
    s.frameIndex = frameIndex_; s.framesSkippedNoContext = framesSkippedNoContext_; s.framesAborted = framesAborted_;
    s.shutdownCalls = shutdownCalls_; s.shutdownRepeats = shutdownRepeats_; s.nativesReleasedAtShutdown = nativesReleased_;
    s.misuseTotal = misuseTotal_;
    s.rejectTotal = rejectTotal_; for (uint32_t i = 0; i < kRejectReasonCount; ++i) s.rejectByReason[i] = rejectByReason_[i];
    s.streamsAccepted = streamsAccepted_; s.streamBytesAccepted = streamBytesAccepted_; s.streamsDiscarded = streamsDiscarded_; s.streamBytesDiscarded = streamBytesDiscarded_;
    s.plansSealed = plansSealed_; s.plansConsumed = plansConsumed_; s.plansDiscarded = plansDiscarded_; s.plansFailed = plansFailed_;
    s.planResourcePinsLive = pinsLive_; s.destroysDeferredByPlan = deferredByPlan_; s.invariantViolations = invariants_;
    s.backendPlanVersion = backendPlanVersion_; s.planContractMismatch = contractMismatch_; s.invalidInstanceId = invalidId_;
    s.planArenaLiveBytes = planLiveBytes_; s.planArenaPeakBytes = planPeakBytes_;
    for (uint32_t i = 0; i < kMisuseKindCount; ++i) s.misuseByKind[i] = misuseByKind_[i];
    if (misuseTotal_) s.lastMisuse = ring_[(misuseTotal_ - 1) % kMisuseRingSize];
    return s;
}

FrameInfo GraphicsExtension::frameInfo() const {
    std::lock_guard<std::mutex> g(stateMtx_);
    FrameInfo f;
    f.instance = id_; f.instanceState = InstanceState(instState_.load()); f.frameState = FrameState(frame_.load());
    f.frameIndex = frameIndex_; f.contextEpoch = epoch_; f.hasContext = hasContext_;
    return f;
}

uint32_t GraphicsExtension::recentMisuse(MisuseRecord* out, uint32_t maxCount) const {
    std::lock_guard<std::mutex> g(stateMtx_);
    const uint32_t have = misuseTotal_ < kMisuseRingSize ? misuseTotal_ : kMisuseRingSize;
    const uint32_t n = have < maxCount ? have : maxCount;
    for (uint32_t i = 0; i < n; ++i) out[i] = ring_[(misuseTotal_ - n + i) % kMisuseRingSize];   // oldest first
    return n;
}

uint32_t GraphicsExtension::recentRejects(RejectRecord* out, uint32_t maxCount) const {
    std::lock_guard<std::mutex> g(stateMtx_);
    const uint32_t have = rejectTotal_ < kRejectRingSize ? rejectTotal_ : kRejectRingSize;
    const uint32_t n = have < maxCount ? have : maxCount;
    for (uint32_t i = 0; i < n; ++i) out[i] = rejectRing_[(rejectTotal_ - n + i) % kRejectRingSize];   // oldest first
    return n;
}

Caps GraphicsExtension::caps() const { std::lock_guard<std::mutex> g(stateMtx_); return caps_; }

}  // namespace gfx
