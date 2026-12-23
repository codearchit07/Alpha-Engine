// world/LineBuild.h - Line3D scene attributes, ribbon geometry and the draw pass (see LineBuild.cpp).
#pragma once
#include "nodes/Nodes.h"
#include <string>
#include <utility>
#include <vector>

namespace TDWorld {
// Applies the alpha:* attributes of a <Line3D> element (names without the "alpha:" prefix).
void applyLineAttrs(Line3D& l, const std::vector<std::pair<std::string, std::string>>& attrs);
// Triangle list (x y z u v r g b a per vertex) of the line's ribbon; `world` = its control points in world space.
void buildLineRibbon(const Line3D& l, const std::vector<Vector3>& world, const Vector3& nodeUp, const Vector3& camPos, std::vector<float>& out);
// Draws every visible Line3D (call inside the scene pass, after the opaque geometry).
void drawLines(const float* VP, float alpha, const Vector3& camPos);
}
