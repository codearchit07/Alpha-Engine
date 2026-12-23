// shared/graphics/IGraphicsService.h — the only graphics surface engine code may depend on, plus the host lifecycle
// interface and diagnostics types.
//
// Threading and locking: see cpp/docs/GraphicsLifecycleContracts.md. In short:
//   any thread : createTexture, destroyTexture, textureState, setExtensionSettings, reconfigureBackend, stats,
//                frameInfo, recentMisuse, recentRejects, caps, setEvents
//   GL thread  : IGraphicsLifecycle::*, beginFrame, renderScene, beginUi, submitUiSegment, endUi, endFrame, finishFrame,
//                abortFrame. These are serialised by the instance; calling one from inside a backend/provider/event
//                callback is rejected (MisuseKind::ReentrantCall).
// Rejected frame operations return false, change nothing, call nothing on the backend and are counted in every build.
#pragma once
#include "shared/graphics/GfxFrame.h"
#include "shared/graphics/GfxPlanSubmit.h"
#include "shared/graphics/GfxTypes.h"

namespace gfx {

struct TextureResult {
    TextureHandle handle;               // null on failure
    FailReason reason = FailReason::None;
};

struct GeometryResult {
    GeometryHandle handle;              // null on failure
    FailReason reason = FailReason::None;
};

struct GraphicsStats {
    uint64_t retainedBytes = 0, budgetBytes = 0;
    uint32_t rejectedBudget = 0;        // creations refused for exceeding the retained budget
    uint32_t rejectedHandles = 0;       // null / stale / bad-index handles presented
    uint32_t crossInstanceRejects = 0;  // handles minted by another instance
    uint32_t skippedDraws = 0;          // draw items skipped because the texture was not Ready
    uint32_t contextEpoch = 0;
    uint32_t liveTextures = 0, retiredSlots = 0, queuedRequests = 0;
    uint32_t uiSegments = 0;
    int64_t  lastRecreateMicros = 0;
    // --- geometry (stage 8.2a) ---
    uint64_t retainedGeometryBytes = 0, geometryBudgetBytes = 0;
    uint32_t rejectedGeometryBudget = 0, liveGeometries = 0, queuedGeometryRequests = 0;
    // --- plan submission (stage 8.2b), cumulative ---
    uint32_t submitsAccepted = 0, submitsRejected = 0;   // submitPlan calls (rejected = frame state, limits, second call in a frame)
    uint32_t drawsSubmitted = 0, drawsAccepted = 0;       // accepted <= submitted; the difference is dropped (see the next counters)
    uint32_t drawsDroppedHandle = 0, drawsDroppedState = 0, drawsDroppedRange = 0, drawsDroppedData = 0;   // bad handle / not Ready / range / index or non-finite data
    // --- lifecycle and frame diagnostics ---
    InstanceId instance = 0;
    InstanceState instanceState = InstanceState::Created;
    FrameState frameState = FrameState::Idle;
    uint32_t frameIndex = 0;            // frames begun
    uint32_t framesSkippedNoContext = 0;// beginFrame calls that returned false because no context is attached (not a misuse)
    uint32_t framesAborted = 0;
    uint32_t shutdownCalls = 0, shutdownRepeats = 0;   // repeats: calls made after the instance was already Closed
    uint32_t nativesReleasedAtShutdown = 0;
    uint32_t misuseTotal = 0;
    // --- v8 (stage 9.5): submit-time rejections by name (every rejection is counted, also when the ring wraps) and accepted streams ---
    uint32_t rejectTotal = 0;
    uint32_t rejectByReason[kRejectReasonCount] = {0};
    uint32_t streamsAccepted = 0;       // streams staged by accepted submitPlan calls (cumulative)
    uint64_t streamBytesAccepted = 0;
    uint32_t streamsDiscarded = 0;      // staged streams dropped because the frame was aborted, lost its context or was shut down before sealing (C10)
    uint64_t streamBytesDiscarded = 0;
    uint32_t misuseByKind[kMisuseKindCount] = {0};
    MisuseRecord lastMisuse;
    // Frame plans. sealed = built by endFrame; consumed = IGfxBackend::execute returned (the backend consumed the plan on the
    // CPU; says nothing about GPU completion or presentation); discarded = sealed but never executed (abort, context loss,
    // surface recreation, shutdown); failed = execute() threw (frame state Failed until abortFrame). Arena figures are bytes.
    uint32_t plansSealed = 0, plansConsumed = 0, plansDiscarded = 0, plansFailed = 0;
    uint32_t planResourcePinsLive = 0;    // backend objects pinned by sealed/executing plans right now
    uint32_t destroysDeferredByPlan = 0;  // native destructions postponed because a live plan referenced the object (cumulative)
    uint32_t invariantViolations = 0;     // contract violations detected on this instance
    uint32_t backendPlanVersion = 0;      // IGfxBackend::planContractVersion() as seen at context creation
    bool planContractMismatch = false;    // backend and extension disagree on FramePlan::kContractVersion: no context is created
    bool invalidInstanceId = false;       // constructed with an id outside 1..kMaxInstanceId: the instance is born Closed
    uint64_t planArenaLiveBytes = 0, planArenaPeakBytes = 0;
};

// Optional listener. Callbacks run on the thread that triggered them with NO internal lock held. Inside a callback the
// resource calls (createTexture, destroyTexture, textureState, setters, stats, ...) are allowed; lifecycle and frame
// calls are rejected as ReentrantCall.
class IGraphicsEvents {
public:
    virtual ~IGraphicsEvents() = default;
    virtual void onResourceFailed(TextureHandle, FailReason) {}
    virtual void onGeometryFailed(GeometryHandle, FailReason) {}
    virtual void onCreateRejected(FailReason, uint64_t /*requestedBytes*/) {}
    virtual void onContextRecreated(uint32_t /*epoch*/, int64_t /*micros*/, uint32_t /*recreated*/, uint32_t /*failed*/) {}
    virtual void onMisuse(const MisuseRecord&) {}
};

class IGraphicsService {
public:
    virtual ~IGraphicsService() = default;
    virtual InstanceId instanceId() const = 0;

    virtual TextureResult createTexture(const TextureDesc& desc, const PixelBlock* pixels) = 0;
    virtual bool destroyTexture(TextureHandle h) = 0;
    virtual bool textureState(TextureHandle h, ResourceState& out) const = 0;   // false = handle not valid here

    // Geometry (any thread, like textures). `data` is copied when the policy is Retained and, until the first native creation runs,
    // for FromSource/Skip too. Retained needs data; FromSource needs desc.policy.source; Skip needs data; FromAsset is invalid.
    virtual GeometryResult createGeometry(const GeometryDesc& desc, const GeometryBlock* data) = 0;
    virtual bool destroyGeometry(GeometryHandle h) = 0;
    virtual bool geometryState(GeometryHandle h, ResourceState& out) const = 0;

    virtual void setExtensionSettings(const ExtensionSettings& s) = 0;   // applied at next beginFrame; ignored once Closed
    virtual void reconfigureBackend(const BackendOptions& o) = 0;        // applied at next beginFrame; ignored once Closed

    // Frame state machine (Idle -> FrameOpen -> UiOpen <-> FrameOpen -> Ended -> Idle). Every method returns whether the
    // operation was accepted. beginFrame also returns false, without counting a misuse, when no context is attached.
    virtual bool beginFrame(uint32_t width, uint32_t height) = 0;
    virtual bool renderScene(const SceneSubmission& s) = 0;
    // Hands the frame's lowered scene work to the extension (same frame-state rule as renderScene: FrameOpen only). Returns whether the
    // submission was accepted as a whole; individual draws that fail validation are dropped and counted. At most one accepted submission
    // per frame; it is embedded in the plan sealed by endFrame().
    virtual bool submitPlan(const PlanSubmission& s) = 0;
    virtual bool beginUi() = 0;
    virtual bool submitUiSegment(const UiSegment& seg) = 0;
    virtual bool endUi() = 0;
    virtual bool endFrame() = 0;
    virtual bool finishFrame() = 0;
    // Recovery: closes whatever is open (UI pass, frame) through the backend when a context is attached, and returns to Idle.
    // From Ended it only returns to Idle. In Idle (or when Closed) it is a no-op returning false and is not a misuse.
    virtual bool abortFrame() = 0;

    virtual GraphicsStats stats() const = 0;
    virtual FrameInfo frameInfo() const = 0;
    // Copies up to `maxCount` of the most recent misuse records, oldest first. Returns how many were copied.
    virtual uint32_t recentMisuse(MisuseRecord* out, uint32_t maxCount) const = 0;
    // v8: the most recent submit-time rejection records (see RejectReason), oldest first; returns how many were copied. Any thread.
    virtual uint32_t recentRejects(RejectRecord* out, uint32_t maxCount) const = 0;
    virtual Caps caps() const = 0;
    virtual void setEvents(IGraphicsEvents* listener) = 0;
};

// Called by the platform host (GL thread). Not for engine code.
class IGraphicsLifecycle {
public:
    virtual ~IGraphicsLifecycle() = default;
    // Every call after the first is treated as a NEW context (U-10), whether or not onContextLost came first.
    // Returns false (and counts a misuse) on a Closed instance, or when the backend fails to attach.
    virtual bool onSurfaceCreated() = 0;
    // Context gone: no GL is issued; native names are forgotten; an open frame is abandoned. Benign no-op once Closed.
    virtual void onContextLost() = 0;
    // Ends the instance. contextCurrent = true: the caller guarantees a valid GL context is current on this thread, and the
    // extension asks the backend to destroy every native object it owns. contextCurrent = false: no destruction call is made;
    // the backend is told through contextLost() and follows its own context-loss cleanup. Idempotent.
    virtual void onShutdown(bool contextCurrent) = 0;
};

}  // namespace gfx
