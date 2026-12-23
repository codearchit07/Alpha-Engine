#pragma once
// =============================================================================
// scripts/PlayerCommon.h
// The native PlayerScript class was removed: the player is now fully controlled
// by assets/scripts/PlayerMover.gs (see Runtime/PlayerBindings.cpp for the engine
// primitives it calls). This header only keeps the includes that files which used
// to pull in PlayerScript.h also rely on (GameAPI, NodeTypes, bullets, utils...).
// =============================================================================
#include "scripts/GameAPI.h"
#include "foundation/EngineSettings.h"
#include "world/World.h"
#include "Runtime/NodeScript.h"
#include "Runtime/ScriptSystem.h"
#include "world/World.h"
#include "Log.h"
#include <math.h>
#include <string.h>
#include "ScriptUtils.h"
#include "foundation/RuntimeState.h"
#include "animation/AnimStates.h"
