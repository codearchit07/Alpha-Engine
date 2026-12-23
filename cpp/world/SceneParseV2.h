#pragma once
// world/SceneParseV2.h  --  the version-2 scene file (<AlphaScene alpha:type="Scene"> with <Resources> + <Scene>), parsed into node descriptions.
// Pure parsing: no engine headers, no file access of its own (prefab files are read through the TextReader the caller supplies).
//
//   <AlphaScene alpha:type="Scene">
//     <Resources>  <ArrayMesh alpha:id="@+id/m" alpha:src="res://Models/a.glb"/>  <Texture2D .../>  <CanvasXml .../>
//                  <Prefab alpha:id="@+id/p" alpha:src="res://Prefabs/P.prefab.xml"/>        (or inline: <Prefab alpha:id=..> nodes </Prefab>)
//     <Scene alpha:name="World">
//        <SkyBox alpha:texture="@id/sky"/>   <Light3D alpha:source=".."/>   <Environment alpha:config="Environment"/>  (assets/Environment.toml overrides the look)
//        <Node3D|Mesh3D|Quad3D|Line3D|StaticBody3D|Collision3D|Cube3D|Capsule3D|Character3D|Camera3D  alpha:id alpha:name alpha:enable alpha:visible
//               alpha:noBatch alpha:inheritRotation alpha:color alpha:size alpha:attachTo alpha:attachBone alpha:transform="Transform3D(..9..)">
//            <MeshInstance alpha:mesh="@id/m" alpha:rig=".." alpha:visible=".."/>   <Script alpha:src=".."/>
//            <BoxCollider3D|SphereCollider3D|CapsuleCollider3D|MeshCollider3D|QuadCollider3D .../>   any node element = a child node
//        <Instance alpha:prefab="@id/p" alpha:name alpha:transform alpha:enable alpha:visible> <Script/> </Instance>
//        <UI alpha:name alpha:ui="canvas_id"> <Script/> </UI>
#include "world/SceneDesc.h"
#include "loaders/MiniXml.h"
#include <functional>
#include <string>
#include <vector>

namespace TDWorld {

using TextReader = std::function<bool(const std::string& assetRelativePath, std::string& outText)>;

struct SceneDoc {
    std::string name;
    std::vector<SceneNodeDesc> nodes;      // file order; `parent` = index of the nesting parent
    std::vector<std::string> warnings;     // non-fatal problems (unknown tags, unresolved references)
};

bool isSceneV2(const MiniXml::Element& root);
// Fills `out`. Returns false (with `err`) only when the file cannot be used at all.
bool parseSceneV2(const MiniXml::Element& root, const TextReader& read, SceneDoc& out, std::string& err);
// A prefab file / resource -> node descriptions appended to `nodes`, the first root re-parented to `parent`.
// Returns the index of the instance root, or -1.
int  expandPrefabFile(const std::string& assetPath, const TextReader& read, std::vector<SceneNodeDesc>& nodes, int parent,
                      const char* overrideName, const float* pos, const float* rot, const float* scl, std::vector<std::string>& warnings);

} // namespace TDWorld
