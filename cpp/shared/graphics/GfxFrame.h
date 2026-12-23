// shared/graphics/GfxFrame.h — instance and frame state vocabulary and misuse diagnostics (backend-neutral, no GL).
#pragma once
#include <cstdint>
#include "shared/graphics/GfxHandle.h"

namespace gfx {

// Lifecycle of one graphics instance (see cpp/docs/GraphicsLifecycleContracts.md).
//   Created      -> no context has ever been attached successfully
//   Running      -> at least one context was attached (a context may currently be absent: see FrameInfo)
//   ShuttingDown -> transient, only observable from callbacks made during onShutdown
//   Closed       -> terminal; every resource handle is stale; creation fails with FailReason::InstanceClosed
enum class InstanceState : uint8_t { Created, Running, ShuttingDown, Closed };

// Frame state machine driven by beginFrame / renderScene / beginUi / submitUiSegment / endUi / endFrame / finishFrame / abortFrame.
// Failed: the backend's execute() threw while the sealed plan was being consumed. The plan is gone (never retried), nothing was
// presented, and only abortFrame() (or a lifecycle event) leaves this state.
enum class FrameState : uint8_t { Idle, FrameOpen, UiOpen, Ended, Failed };

// Why an operation was rejected. None means "not a misuse".
enum class MisuseKind : uint8_t {
    None = 0,
    BeginFrameWhileOpen,      // beginFrame while FrameOpen or UiOpen
    BeginFrameBeforeFinish,   // beginFrame while Ended (finishFrame or abortFrame not called yet)
    RenderSceneOutsideFrame,  // renderScene while Idle or Ended
    RenderSceneWhileUiOpen,   // renderScene after beginUi
    BeginUiOutsideFrame,      // beginUi while Idle or Ended
    BeginUiWhileUiOpen,       // beginUi twice
    SubmitUiOutsideUi,        // submitUiSegment without beginUi
    EndUiOutsideUi,           // endUi without beginUi
    EndFrameOutsideFrame,     // endFrame while Idle or Ended
    EndFrameWhileUiOpen,      // endFrame before endUi
    FinishFrameOutsideEnded,  // finishFrame when the frame is not Ended
    FrameCallAfterShutdown,   // any frame call on a Closed instance
    LifecycleAfterShutdown,   // onSurfaceCreated on a Closed instance
    ReentrantCall,            // a lifecycle or frame call made from inside a backend/provider/event callback
    FrameFailed,              // any frame call except abortFrame while the frame is Failed
    Count
};
constexpr uint32_t kMisuseKindCount = uint32_t(MisuseKind::Count);
constexpr uint32_t kMisuseRingSize = 16;

inline const char* misuseName(MisuseKind k) {
    static const char* const n[] = {"None", "BeginFrameWhileOpen", "BeginFrameBeforeFinish", "RenderSceneOutsideFrame",
        "RenderSceneWhileUiOpen", "BeginUiOutsideFrame", "BeginUiWhileUiOpen", "SubmitUiOutsideUi", "EndUiOutsideUi",
        "EndFrameOutsideFrame", "EndFrameWhileUiOpen", "FinishFrameOutsideEnded", "FrameCallAfterShutdown",
        "LifecycleAfterShutdown", "ReentrantCall", "FrameFailed"};
    return uint32_t(k) < kMisuseKindCount ? n[uint32_t(k)] : "?";
}
inline const char* frameStateName(FrameState s) {
    switch (s) { case FrameState::Idle: return "Idle"; case FrameState::FrameOpen: return "FrameOpen";
                 case FrameState::UiOpen: return "UiOpen"; case FrameState::Ended: return "Ended"; default: return "Failed"; }
}
inline const char* instanceStateName(InstanceState s) {
    switch (s) { case InstanceState::Created: return "Created"; case InstanceState::Running: return "Running";
                 case InstanceState::ShuttingDown: return "ShuttingDown"; default: return "Closed"; }
}

// One rejected operation: enough to identify what was invalid and which graphics instance it happened on.
struct MisuseRecord {
    InstanceId instance = 0;
    MisuseKind kind = MisuseKind::None;
    FrameState frameState = FrameState::Idle;   // state at the moment of the call
    uint32_t frameIndex = 0;                    // frames begun so far
    uint32_t sequence = 0;                      // 1-based running count of misuse on this instance
};

// ---- v8 (stage 9.5): named submit-time rejections (GraphicsExtension::submitPlan). A Call-scope reason refuses the whole call atomically; a
// Draw-scope reason drops that draw only. Counted in GraphicsStats::rejectByReason and kept in a bounded ring (IGraphicsService::recentRejects).
// Execution-time skips of contract-valid draws are a different mechanism (backend counters) and are never rejects. ----
enum class RejectScope : uint8_t { Call, Draw };
enum class RejectReason : uint8_t {
    None = 0,
    StreamCountExceeded, StreamBytesExceeded, StreamNullData, StreamBadLayout, StreamBadStride,   // call
    StreamIndexInvalid, StreamAndGeometry, StreamRangeInvalid, VertexCountMultiple,                // draw
    PipelineInvalid, TopologyInvalid, BlendInvalid, DepthBitsInvalid, CombinationNotAllowed,
    ColorInvalid, EnvMissing, ResourceInvalid,
    PostEnvMissing, PostEnvInvalid, PostPassInvalid,                                                // v9 (call)
    InstanceStreamInvalid, InstanceCountInvalid,                                                    // v10 (draw)
    Count
};
constexpr uint32_t kRejectReasonCount = uint32_t(RejectReason::Count);
constexpr uint32_t kRejectRingSize = 16;
inline const char* rejectName(RejectReason r) {
    static const char* const n[] = {"None", "StreamCountExceeded", "StreamBytesExceeded", "StreamNullData", "StreamBadLayout", "StreamBadStride",
        "StreamIndexInvalid", "StreamAndGeometry", "StreamRangeInvalid", "VertexCountMultiple", "PipelineInvalid", "TopologyInvalid", "BlendInvalid",
        "DepthBitsInvalid", "CombinationNotAllowed", "ColorInvalid", "EnvMissing", "ResourceInvalid", "PostEnvMissing", "PostEnvInvalid", "PostPassInvalid", "InstanceStreamInvalid", "InstanceCountInvalid"};
    return uint32_t(r) < kRejectReasonCount ? n[uint32_t(r)] : "?";
}
struct RejectRecord {
    InstanceId instance = 0;
    RejectReason reason = RejectReason::None;
    RejectScope scope = RejectScope::Call;
    uint32_t frameIndex = 0;     // frames begun so far
    uint32_t sequence = 0;       // 1-based running count of rejections on this instance
    uint32_t passIndex = 0xFFFFFFFFu;
    uint32_t itemIndex = 0xFFFFFFFFu;   // stream index for table-level reasons, draw index within its pass for draw-level reasons
};

struct FrameInfo {
    InstanceId instance = 0;
    InstanceState instanceState = InstanceState::Created;
    FrameState frameState = FrameState::Idle;
    uint32_t frameIndex = 0;     // number of frames begun
    uint32_t contextEpoch = 0;   // number of context creations attempted
    bool hasContext = false;
};

}  // namespace gfx
