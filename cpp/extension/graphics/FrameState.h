// extension/graphics/FrameState.h — the frame state machine as a pure table (no state, no locks, no backend).
#pragma once
#include "shared/graphics/GfxFrame.h"

namespace gfx {

enum class FrameOp : uint8_t { BeginFrame, RenderScene, BeginUi, SubmitUi, EndUi, EndFrame, FinishFrame, AbortFrame };
constexpr uint32_t kFrameOpCount = 8;

struct FrameTransition {
    bool allowed;        // the operation is accepted
    FrameState next;     // state after an accepted operation
    MisuseKind misuse;   // for a rejected operation: why. None = benign no-op (only AbortFrame while Idle)
};

inline FrameTransition frameTransition(FrameState s, FrameOp op) {
    using S = FrameState; using K = MisuseKind; using O = FrameOp;
    auto ok = [](S n) { return FrameTransition{true, n, K::None}; };
    auto no = [&](K k) { return FrameTransition{false, s, k}; };
    switch (s) {
    case S::Idle:
        switch (op) {
        case O::BeginFrame:  return ok(S::FrameOpen);
        case O::RenderScene: return no(K::RenderSceneOutsideFrame);
        case O::BeginUi:     return no(K::BeginUiOutsideFrame);
        case O::SubmitUi:    return no(K::SubmitUiOutsideUi);
        case O::EndUi:       return no(K::EndUiOutsideUi);
        case O::EndFrame:    return no(K::EndFrameOutsideFrame);
        case O::FinishFrame: return no(K::FinishFrameOutsideEnded);
        case O::AbortFrame:  return no(K::None);
        } break;
    case S::FrameOpen:
        switch (op) {
        case O::BeginFrame:  return no(K::BeginFrameWhileOpen);
        case O::RenderScene: return ok(S::FrameOpen);
        case O::BeginUi:     return ok(S::UiOpen);
        case O::SubmitUi:    return no(K::SubmitUiOutsideUi);
        case O::EndUi:       return no(K::EndUiOutsideUi);
        case O::EndFrame:    return ok(S::Ended);
        case O::FinishFrame: return no(K::FinishFrameOutsideEnded);
        case O::AbortFrame:  return ok(S::Idle);
        } break;
    case S::UiOpen:
        switch (op) {
        case O::BeginFrame:  return no(K::BeginFrameWhileOpen);
        case O::RenderScene: return no(K::RenderSceneWhileUiOpen);
        case O::BeginUi:     return no(K::BeginUiWhileUiOpen);
        case O::SubmitUi:    return ok(S::UiOpen);
        case O::EndUi:       return ok(S::FrameOpen);
        case O::EndFrame:    return no(K::EndFrameWhileUiOpen);
        case O::FinishFrame: return no(K::FinishFrameOutsideEnded);
        case O::AbortFrame:  return ok(S::Idle);
        } break;
    case S::Ended:
        switch (op) {
        case O::BeginFrame:  return no(K::BeginFrameBeforeFinish);
        case O::RenderScene: return no(K::RenderSceneOutsideFrame);
        case O::BeginUi:     return no(K::BeginUiOutsideFrame);
        case O::SubmitUi:    return no(K::SubmitUiOutsideUi);
        case O::EndUi:       return no(K::EndUiOutsideUi);
        case O::EndFrame:    return no(K::EndFrameOutsideFrame);
        case O::FinishFrame: return ok(S::Idle);
        case O::AbortFrame:  return ok(S::Idle);
        } break;
    case S::Failed:   // execute() threw: the only way out is abortFrame (or a lifecycle event handled by the extension)
        switch (op) {
        case O::AbortFrame:  return ok(S::Idle);
        default:             return no(K::FrameFailed);
        } break;
    }
    return no(K::None);
}

}  // namespace gfx
