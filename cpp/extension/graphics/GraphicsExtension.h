// extension/graphics/GraphicsExtension.h — graphics extension runtime (Stage 4.1): instance lifecycle and shutdown, explicit
// frame state machine, misuse diagnostics, resource tables, request queue, recreation, budget, staged settings.
// It owns no GL: every native-object operation goes through shared/graphics/IGfxBackend.h.
// Depends only on shared/graphics and the C++ standard library.
// Frame plans (Stage 4.6): endFrame seals a FramePlan in a per-frame arena, finishFrame hands it to IGfxBackend::execute and
// releases it when execute returns (Inline mode). Plan lifetime and snapshot rules: shared/graphics/FramePlan.h.
// Locking and callback rules: cpp/docs/GraphicsLifecycleContracts.md (section 4). Summary:
//   * stateMtx_ guards tables, queue, settings, counters, instance state. It is NEVER held while calling the backend, a
//     provider, an asset source, an event listener or the invariant handler.
//   * execMtx_ serialises GL-thread operations (lifecycle, frame, shutdown) and may be held across backend calls.
//   * lock order: execMtx_ before stateMtx_, never the reverse.
//   * resource work that needs a callback uses snapshot (under stateMtx_) -> execute (no lock) -> commit (under stateMtx_,
//     re-validating the handle); a native object whose resource was destroyed meanwhile is destroyed afterwards.
#pragma once
#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>
#include "extension/graphics/FrameState.h"
#include <vector>
#include "extension/graphics/PlanArena.h"
#include "extension/graphics/ResourcePins.h"
#include "shared/graphics/FramePlan.h"
#include "shared/graphics/HostServices.h"
#include "shared/graphics/IGfxBackend.h"
#include "shared/graphics/IGraphicsService.h"
#include "shared/graphics/GfxUi.h"
#include "extension/graphics/ui/UiRecorderPorts.h"

namespace gfx {

class GraphicsExtension final : public IGraphicsService, public IGraphicsLifecycle {
public:
    // `backend` must outlive the extension. `assets` may be null (FromAsset then fails with SourceMissing).
    // `maxGeneration` exists so tests can reach slot retirement quickly; production uses the default.
    GraphicsExtension(InstanceId id, IGfxBackend& backend, const GraphicsConfig& cfg, IAssetSource* assets = nullptr,
                      uint32_t maxGeneration = kMaxGeneration);
    // Host-service form: optional asset source, log sink and clock, all owned by the host (see HostServices.h).
    GraphicsExtension(InstanceId id, IGfxBackend& backend, const GraphicsConfig& cfg, const HostServices& host,
                      uint32_t maxGeneration = kMaxGeneration);
    // Issues no backend call. The owner must call onShutdown() first (see GraphicsLifecycleContracts.md).
    ~GraphicsExtension() override;

    // IGraphicsService
    InstanceId instanceId() const override { return id_; }
    TextureResult createTexture(const TextureDesc& desc, const PixelBlock* pixels) override;
    bool destroyTexture(TextureHandle h) override;
    bool textureState(TextureHandle h, ResourceState& out) const override;
    GeometryResult createGeometry(const GeometryDesc& desc, const GeometryBlock* data) override;
    bool destroyGeometry(GeometryHandle h) override;
    bool geometryState(GeometryHandle h, ResourceState& out) const override;
    void setExtensionSettings(const ExtensionSettings& s) override;
    void reconfigureBackend(const BackendOptions& o) override;
    bool beginFrame(uint32_t width, uint32_t height) override;
    bool renderScene(const SceneSubmission& s) override;
    bool submitPlan(const PlanSubmission& s) override;
    bool beginUi() override;
    bool submitUiSegment(const UiSegment& seg) override;
    // UI recorder support (GL thread, like the frame calls). Resolves a texture handle for a UI draw with the same checks as renderScene:
    // wrong-instance / stale / not-Ready handles are Rejected and counted; an accepted object is pinned for the frame's plan while a
    // frame is open. The null handle is Untextured. Never touches the backend.
    UiTexResolve resolveUiTexture(TextureHandle h, BackendResourceId& native);
    bool endUi() override;
    bool endFrame() override;
    bool finishFrame() override;
    bool abortFrame() override;
    GraphicsStats stats() const override;
    FrameInfo frameInfo() const override;
    uint32_t recentMisuse(MisuseRecord* out, uint32_t maxCount) const override;
    uint32_t recentRejects(RejectRecord* out, uint32_t maxCount) const override;
    Caps caps() const override;
    void setEvents(IGraphicsEvents* listener) override;

    // IGraphicsLifecycle (GL thread)
    bool onSurfaceCreated() override;
    // GL-thread operation: executes pending native destructions now, EXCEPT objects referenced by a live (sealed or executing)
    // plan, which stay queued (counted in destroysDeferredByPlan) until that plan ends. Returns how many objects were destroyed.
    // Valid between frames and while a plan is sealed; rejected as ReentrantCall from a callback.
    uint32_t flushDestroyQueue();
    void onContextLost() override;
    void onShutdown(bool contextCurrent) override;

    ExtensionSettings extensionSettings() const;   // current (applied) settings
    BackendOptions backendOptions() const;         // current (applied) options

private:
    struct TextureRec {
        BackendResourceId native;
        ResourceState state = ResourceState::Pending;
        TextureDesc desc;
        std::shared_ptr<const std::vector<uint8_t>> pixels;   // Retained copy, or a temporary copy until the first create runs
        uint64_t retainedBytes = 0;                            // bytes charged to the budget (Retained policy only)
    };
    struct GeometryRec {
        BackendResourceId native;
        ResourceState state = ResourceState::Pending;
        GeometryDesc desc;
        std::shared_ptr<const std::vector<uint8_t>> data;   // Retained copy, or a temporary copy until the first create runs
        uint64_t retainedBytes = 0;                          // bytes charged to the geometry budget (Retained policy only)
    };
    struct GeoRequest { bool create; GeometryHandle handle; BackendResourceId native; };   // create, or destroy a native object
    struct GeoWork { GeometryHandle h; GeometryDesc desc; std::shared_ptr<const std::vector<uint8_t>> data; };
    enum class ReqKind : uint8_t { Create, DestroyNative };
    struct Request { ReqKind kind; TextureHandle handle; BackendResourceId native; };
    using EventFn = std::function<void(IGraphicsEvents&)>;

    // Everything a backend/provider call needs, copied out under stateMtx_.
    struct CreateWork { TextureHandle h; TextureDesc desc; std::shared_ptr<const std::vector<uint8_t>> pixels; };
    struct CreateOutcome { bool ok = false; BackendResourceId native; FailReason why = FailReason::None; };
    enum class Realized : uint8_t { Skipped, Created, Failed, Orphaned };

    class ExecGuard;
    friend class ExecGuard;
    class PlanGuard;
    friend class PlanGuard;

    void dispatch(std::vector<EventFn>& ev);                       // takes stateMtx_ briefly, calls listener unlocked
    void hostLog(LogLevel lv, const char* msg);                    // no lock held; host callback
    int64_t nowMicros();                                           // host clock or steady_clock; no lock held
    void sealPlan();                                               // exec held: builds the frame's FramePlan in plan_ (endFrame)
    enum class PlanEnd : uint8_t { Consumed, Discarded, Failed };
    void releasePlan(PlanEnd how);
    void invariant(const char* what);                              // per-instance: count, host log, optional abort                               // exec held: frees the plan arena, updates counters
    void noteMisuse(MisuseKind k);                                 // must not be called with stateMtx_ held
    void noteRejectLocked(RejectReason r, RejectScope sc, uint32_t pass, uint32_t item);   // stateMtx_ held by the caller; v8 submit-time rejection
    void discardStagedStreams();                                   // exec held: drops the unsealed frame's stream copy and counts it (C10)
    bool admitFrameOp(FrameOp op, FrameTransition& t);            // common frame-op prologue (exec held by caller): Closed + table check, counts misuse
    // resource work
    bool snapshotCreate(TextureHandle h, CreateWork& w);           // stateMtx_
    CreateOutcome executeCreate(const CreateWork& w);              // NO lock: provider / asset / backend calls
    bool commitCreate(TextureHandle h, const CreateOutcome& o, std::vector<EventFn>& ev, bool& orphan);   // stateMtx_
    Realized realize(TextureHandle h, std::vector<EventFn>& ev);   // snapshot + execute + commit (+ orphan cleanup)
    void drainQueue(std::vector<EventFn>& ev);
    bool markLostState();                                          // stateMtx_; true when a context was attached
    void rebuildTextures(std::vector<EventFn>& ev);
    std::vector<TextureHandle> collectHandles(bool lostOnly, bool readyOnly);
    // geometry work (same lock discipline as textures: no lock across provider/backend calls)
    bool snapshotGeo(GeometryHandle h, GeoWork& w);                // stateMtx_
    CreateOutcome executeGeo(const GeoWork& w);                    // NO lock
    bool commitGeo(GeometryHandle h, const CreateOutcome& o, std::vector<EventFn>& ev, bool& orphan);   // stateMtx_
    Realized realizeGeo(GeometryHandle h, std::vector<EventFn>& ev);
    void drainGeoQueue(std::vector<EventFn>& ev);
    std::vector<GeometryHandle> collectGeoHandles();               // Lost and not Skip

    const InstanceId id_;
    IGfxBackend& backend_;
    IAssetSource* assets_;
    HostServices host_;                                            // immutable after construction

    std::mutex execMtx_;                                           // GL-thread serialisation; held across backend calls
    std::atomic<std::thread::id> execOwner_{};                     // thread currently inside an exec section (re-entry detection)

    mutable std::mutex stateMtx_;                                  // see header comment; never held across callbacks
    HandleTable<TextureTag, TextureRec> textures_;
    HandleTable<GeometryTag, GeometryRec> geometries_;
    std::vector<GeoRequest> gqueue_;
    uint64_t retainedGeoBytes_ = 0;
    uint32_t rejectedGeoBudget_ = 0;
    std::vector<Request> queue_;
    GraphicsConfig config_;
    std::optional<ExtensionSettings> stagedExt_;
    std::optional<BackendOptions> stagedBackend_;
    Caps caps_;
    IGraphicsEvents* events_ = nullptr;
    bool hasContext_ = false;
    uint32_t epoch_ = 0;
    uint64_t retainedBytes_ = 0;
    uint32_t rejectedBudget_ = 0, rejectedHandles_ = 0, crossInstance_ = 0, skippedDraws_ = 0, uiSegments_ = 0;
    uint32_t framesSkippedNoContext_ = 0, framesAborted_ = 0, shutdownCalls_ = 0, shutdownRepeats_ = 0, nativesReleased_ = 0;
    uint32_t frameIndex_ = 0, misuseTotal_ = 0;
    uint32_t rejectTotal_ = 0, rejectByReason_[kRejectReasonCount] = {0};   // v8 submit-time rejections (stateMtx_)
    std::array<RejectRecord, kRejectRingSize> rejectRing_{};
    uint32_t streamsAccepted_ = 0, streamsDiscarded_ = 0; uint64_t streamBytesAccepted_ = 0, streamBytesDiscarded_ = 0;   // stateMtx_
    uint32_t misuseByKind_[kMisuseKindCount] = {0};
    std::array<MisuseRecord, kMisuseRingSize> ring_{};
    int64_t lastRecreateMicros_ = 0;
    // Frame plan state. frameSnap_/plan_/arena_ are touched only inside exec sections; counters under stateMtx_.
    struct FrameSnap { uint32_t width = 0, height = 0, frameIndex = 0, epoch = 0; float scale = 1.0f; };
    FrameSnap frameSnap_;
    PlanArena arena_;
    ResourcePins pins_;                                            // exec-only; scoped to plan lifetimes
    std::vector<BackendResourceId> frameRefs_;                     // exec-only; objects the current frame drew with
    // Stage 8.2b: the frame's validated submission, staged until sealPlan copies it into the arena. Exec-only; cleared at beginFrame.
    struct StagedPass { PassKind kind; uint32_t first, count; uint8_t cascade; };
    bool haveSubmission_ = false;
    std::vector<StagedPass> stagedPasses_;
    std::vector<DrawCmd> stagedDraws_;
    std::vector<float> stagedTransforms_, stagedPalette_;
    std::vector<uint8_t> stagedStreamData_;                         // v8: the frame's copied vertex streams, back to back (exec-only)
    std::vector<StreamPlan> stagedStreams_;
    bool stagedHasEnv_ = false;                                    // stage 9.3a: the submission's validated SceneEnv (copied into the plan at sealing)
    SceneEnv stagedEnv_;
    bool stagedHasPost_ = false;                                   // v9: the submission's validated PostEnv (copied into the plan at sealing)
    PostEnv stagedPost_;
    uint32_t submitsAccepted_ = 0, submitsRejected_ = 0, drawsSubmitted_ = 0, drawsAccepted_ = 0;
    uint32_t dropHandle_ = 0, dropState_ = 0, dropRange_ = 0, dropData_ = 0;
    bool isReferencedNow(BackendResourceId id) const;             // pinned by a live plan OR referenced by the open frame's staged work
    bool abortOnInvariant_ = false;
    uint32_t plansFailed_ = 0, pinsLive_ = 0, deferredByPlan_ = 0, invariants_ = 0, backendPlanVersion_ = 0;
    bool contractMismatch_ = false;
    bool invalidId_ = false;                                       // constructed with an id outside 1..kMaxInstanceId: born Closed
    void adoptIdPolicy();                                          // ctor helper
    const FramePlan* plan_ = nullptr;
    uint32_t plansSealed_ = 0, plansConsumed_ = 0, plansDiscarded_ = 0;
    uint64_t planLiveBytes_ = 0, planPeakBytes_ = 0;
    bool everCreated_ = false;

    // Written under execMtx_ (frame) or stateMtx_ (instance); atomic so stats()/frameInfo() can read from any thread.
    std::atomic<uint8_t> instState_{uint8_t(InstanceState::Created)};
    std::atomic<uint8_t> frame_{uint8_t(FrameState::Idle)};
};

}  // namespace gfx
