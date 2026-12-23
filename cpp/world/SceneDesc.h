#pragma once
// world/SceneDesc.h  --  what a scene file asks for, as plain data (the output of the parsers, the input of the spawner).
// Std-only on purpose: the parsers are unit-tested on a host without the engine.
#include <stdint.h>
#include <string>
#include <utility>
#include <vector>

namespace TDWorld {

// what a collider child asks for
struct ParsedCollision {
    enum Type { None, Box, Sphere, Capsule, Mesh } type = None;
    float size[3]   = {1,1,1};
    float radius    = 0.5f;
    float height    = 2.0f;
    float center[3] = {0,0,0};
    bool  trigger   = false;     // a trigger volume: overlaps are reported, nothing is blocked
    int   layer     = -1;        // alpha:layer (see world/Layers.h); -1 = not given: the node kind's default
    int   mask      = 0;         // alpha:mask: the layers it interacts with; only meaningful when maskSet
    bool  maskSet   = false;
};

// What a scene element asks to be: it only decides which node STRUCT is created (the node carries no kind, its struct is its type).
// Sky and UI are payload kinds: Sky makes no node (it sets the skybox), UI makes a plain Node3D that hosts scripts and a canvas.
enum class SceneType : uint8_t { Generic, Mesh, Collision, StaticBody, Cube, Capsule, Quad, Character, Camera, Light, Sky, UI, Line };

// <Script alpha:src="..." [alpha:role="local|ai"]> <Param alpha:name=".." alpha:value=".."/> </Script>
//  role empty : attached to this node when the scene is spawned.
//  role set   : not attached here: it is a scene-wide rule, applied to EVERY participant of that role the match spawns (the old "$ai").
//  params     : per-node [Export] overrides (read by the script through [Export] fields); set before the script is added.
struct SceneScript {
    std::string path;       // "res://scripts/PlayerMover.gsrc" (the extension is ignored by the loader: the file name is the class)
    std::string role;       // "", "local", "ai"
    std::vector<std::pair<std::string, std::string>> params;
};

constexpr float kUnset = -1.0e9f;   // an alpha: tunable the scene file did not write

struct SceneNodeDesc {
    char  name[64]       = "Node";
    char  sid[48]        = "";
    char  mesh[128]      = "";
    char  sky[128]       = "";
    char  lgt[128]       = "";
    char  env[128]       = "";                   // <Environment alpha:config>: the environment toml (res:// path)
    char  rig[32]        = "";
    bool  pivotCenter    = false;   // <MeshInstance alpha:pivot="center">: the model's bounding-box centre is its origin
    char  parentName[64] = "";
    char  ui[128]        = "";                   // UI node: the CanvasXml file (assets-relative)
    float pos[3]   = {0,0,0};
    float rot[3]   = {0,0,0};
    float scale[3] = {1,1,1};
    bool  render = true, player = false, enemy = false, noBatch = false, inheritRotation = true;
    bool  isSky = false, isEnv = false, nameSet = false, meshVisibleSet = false;
    bool  enabled = true;                        // alpha:enable="false": the node starts switched off (SetActive(false))
    int   hp = -1, team = -1;
    float color[3] = {1.f, 1.f, 1.f};   // Cube3D / Capsule3D / Quad3D: alpha:color="r,g,b" (0..1)
    float quadSize[2] = {100.f, 100.f};          // Quad3D: alpha:size="width,depth" in metres before the node's scale
    char  attachNode[64] = "", attachBone[64] = "";
    int   parent = -1;                           // index into the desc vector of the NESTING parent
    bool  showOnLoad = false;                    // <Canvas alpha:show="true">: pushed as the visible screen as soon as it is registered
    bool  overlayCanvas = false;                 // <Canvas alpha:overlay="true">: an overlay screen, drawn above the screen on top of the stack
    bool  persistentCanvas = false;              // <Canvas alpha:persistent="true">: survives a Single scene load (with its view scripts): the loading screen
    int   sortOrder = 0;                         // <Canvas alpha:sortOrder>: kept for the screen stack (overlays only so far)
    bool  worldSpace = false;                    // <Canvas alpha:renderMode="WorldSpace"> (or views nested in a 3D node): anchored to the parent node in the world
    std::string inlineUi;                        // views written INSIDE the scene file: the <Canvas> element re-serialised, inflated like a canvas file
    // <Character3D alpha:skinWidth alpha:stepUp>  (was engine_config.toml "player")
    float skinWidth = kUnset, stepUp = kUnset;
    // <Camera3D alpha:fovDefault alpha:distance alpha:rightOffset alpha:eyeHeight alpha:maxPitch alpha:minPitch>  (was engine_config.toml "camera")
    float camFov = kUnset, camDistance = kUnset, camRightOffset = kUnset, camEyeHeight = kUnset, camMaxPitch = kUnset, camMinPitch = kUnset;
    std::vector<std::pair<std::string, std::string>> lineAttrs;   // <Line3D>: its alpha:* attributes (names without the prefix), applied by applyLineAttrs()
    SceneType kind = SceneType::Generic;
    int   line = 0;
    ParsedCollision col;
    std::vector<SceneScript> scripts;            // <Script> children
};

} // namespace TDWorld
