// =============================================================================
// engine/RuntimeState.cpp  -  definitions for RuntimeState.h
// =============================================================================
#include "RuntimeState.h"

float gLookDX = 0.f, gLookDY = 0.f;
bool  gDebugDrawColliders = false;
bool  gDebugShowHitboxes = false;
bool  gJustJumped   = false;
bool  gDbgFarShadow  = true;
bool  gDbgMidShadow  = true;     // Debug panel: the mid cascade on / off
bool  gDbgSkinLod    = false;      // engine_config.toml [Render] animLod
float gDbgAnimScale  = 1.0f;
float gDbgAnimLod0   = 20.f;
float gDbgAnimLod1   = 50.f;
float gDbgAnimLod2   = 100.f;
float gDbgDrawDist   = 0.f;
bool  gDbgShadowCull = true;
float gStat3dCpuMs   = 0.f;
float gStatSkinMs    = 0.f;
float gStatReskinned = 0.f;
int   gStatAnimated  = 0;
int   gStatNodes     = 0;
