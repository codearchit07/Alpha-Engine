#pragma once
// world/NodeRig.h -- apply an Rigs/<Name>.toml rig to a node (the node-level entry point of AnimData; animation/ itself is node-free).
struct Node3D;
namespace TDWorld { void applyRigToNode(Node3D* n, const char* rigName); }
