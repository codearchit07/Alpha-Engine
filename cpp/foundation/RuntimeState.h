#pragma once
// =============================================================================
// engine/RuntimeState.h  -  small shared runtime flags (plain values, no objects)
// Defined in RuntimeState.cpp. Gameplay state itself lives in the G# scripts (Session.gs, GameState.gs, Weapon.gs, ...).
// =============================================================================

// -- input flags, written by the HUD widgets / read by animation + UI
// -- touch-drag pixels on the view-steering finger since a script last read them (Input.Axis("Horizontal"/"Vertical")).
// Native only RECORDS the drag; what it means (yaw, pitch, sensitivity, ADS) is decided in Camera.gs.
extern float gLookDX, gLookDY;
// -- Settings-screen toggles
extern bool  gDebugDrawColliders; // engine_config.toml [Debug] draw-colliders: wireframe of every collider in the scene
extern bool  gDebugShowHitboxes; // draw head/body hitbox wireframes
extern bool  gJustJumped;        // set by TDWorld::jump(), cleared next fixed step
// -- Debug-panel render / perf switches (DebugPanel.gs via Engine.SetBool / SetFloat)
extern bool  gDbgFarShadow;
extern bool  gDbgMidShadow;
extern bool  gDbgSkinLod;
extern float gDbgAnimScale;      // animation speed multiplier: 1 = normal, 0 = freeze
extern float gDbgAnimLod0;       // m: full-rate animation inside this range
extern float gDbgAnimLod1;       // m: half-rate (30 fps) up to here
extern float gDbgAnimLod2;       // m: ~10 fps up to here; beyond = pose frozen
extern float gDbgDrawDist;       // m: don't draw / animate beyond this (0 = unlimited)
extern bool  gDbgShadowCull;
// -- live 3D-pass stats, published by TDWorld::render() about twice a second
extern float gStat3dCpuMs;
extern float gStatSkinMs;
extern float gStatReskinned;
extern int   gStatAnimated;
extern int   gStatNodes;
