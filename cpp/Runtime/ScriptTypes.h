#pragma once
// =============================================================================
// Runtime/ScriptTypes.h — plain types shared across the ScriptBridge boundary
// =============================================================================
// Deliberately trivial and dependency-free: no gs_*.h include here, ever.
// This is what ScriptComponent.h / Node3D / anything else in the engine
// actually sees of "a script instance" — an opaque handle, nothing more.
// =============================================================================
#include <cstdint>

// Opaque reference to one script instance running inside the GScript VM.
// Generation-based (same "slot map" pattern you'd use for any handle that
// crosses a native<->VM or native<->script boundary): a stale handle whose
// slot has since been reused resolves to invalid instead of aliasing the
// wrong instance or dereferencing freed VM state. See ScriptBridge.cpp for
// the slot table this indexes into.
struct ScriptHandle {
    uint32_t index      = 0;
    uint32_t generation = 0;   // 0 == "never assigned" — see kInvalidScriptHandle

    bool isValid() const { return generation != 0; }
    bool operator==(const ScriptHandle& o) const { return index == o.index && generation == o.generation; }
    bool operator!=(const ScriptHandle& o) const { return !(*this == o); }
};

static constexpr ScriptHandle kInvalidScriptHandle{};
