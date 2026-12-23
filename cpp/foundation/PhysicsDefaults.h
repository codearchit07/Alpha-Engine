#pragma once
// Physics fallback constants shared by world/ (Collider.h) and foundation/EngineSettings.h.
// Moved out of EngineSettings.h so world/ no longer includes engine/ (ENGINE_CONTRACT.md, Scene.World).
// Value and linkage are unchanged from the original definition in EngineSettings.h.
static constexpr float kDefaultGravity     = -9.81f;
