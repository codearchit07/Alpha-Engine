// Runtime/Line3DBindings.cpp
#include "Line3DBindings.h"
#include <algorithm>
#include <cstring>

using namespace Line3DBindings;

float Line3DBindings::GetWidth(Line3D* s)      { return s ? s->startWidth : 0.f; }
void  Line3DBindings::SetWidth(Line3D* s, float v) { if (s) { s->startWidth = v; s->endWidth = v; } }
float Line3DBindings::GetStartWidth(Line3D* s) { return s ? s->startWidth : 0.f; }
void  Line3DBindings::SetStartWidth(Line3D* s, float v) { if (s) s->startWidth = v; }
float Line3DBindings::GetEndWidth(Line3D* s)   { return s ? s->endWidth : 0.f; }
void  Line3DBindings::SetEndWidth(Line3D* s, float v) { if (s) s->endWidth = v; }
bool  Line3DBindings::GetLoop(Line3D* s)       { return s && s->loop; }
void  Line3DBindings::SetLoop(Line3D* s, bool v) { if (s) s->loop = v; }
bool  Line3DBindings::GetWorldSpace(Line3D* s) { return s && s->worldSpace; }
void  Line3DBindings::SetWorldSpace(Line3D* s, bool v) { if (s) s->worldSpace = v; }
bool  Line3DBindings::GetSmooth(Line3D* s)     { return s && s->smooth; }
void  Line3DBindings::SetSmooth(Line3D* s, bool v) { if (s) s->smooth = v; }
bool  Line3DBindings::GetGradient(Line3D* s)   { return s && s->gradient; }
void  Line3DBindings::SetGradient(Line3D* s, bool v) { if (s) s->gradient = v; }
int   Line3DBindings::GetTextureMode(Line3D* s) { return s ? s->textureMode : 0; }
void  Line3DBindings::SetTextureMode(Line3D* s, int v) { if (s) s->textureMode = v ? Line3D::TexTile : Line3D::TexStretch; }
int   Line3DBindings::GetAlignment(Line3D* s)  { return s ? s->alignment : 0; }
void  Line3DBindings::SetAlignment(Line3D* s, int v) { if (s) s->alignment = v ? Line3D::AlignTransform : Line3D::AlignView; }
int   Line3DBindings::GetCapMode(Line3D* s)    { return s ? s->capMode : 0; }
void  Line3DBindings::SetCapMode(Line3D* s, int v) { if (s) s->capMode = v ? Line3D::CapRound : Line3D::CapOpen; }
int   Line3DBindings::GetJoinMode(Line3D* s)   { return s ? s->joinMode : 0; }
void  Line3DBindings::SetJoinMode(Line3D* s, int v) { if (s) s->joinMode = v ? Line3D::JoinBevel : Line3D::JoinMiter; }
bool  Line3DBindings::GetVisible(Line3D* s)    { return s && s->visible; }
void  Line3DBindings::SetVisible(Line3D* s, bool v) { if (s) s->visible = v; }
bool  Line3DBindings::GetAdditive(Line3D* s)   { return s && s->additive; }
void  Line3DBindings::SetAdditive(Line3D* s, bool v) { if (s) s->additive = v; }
bool  Line3DBindings::GetDepthTest(Line3D* s)  { return s && s->depthTest; }
void  Line3DBindings::SetDepthTest(Line3D* s, bool v) { if (s) s->depthTest = v; }
bool  Line3DBindings::GetDepthWrite(Line3D* s) { return s && s->depthWrite; }
void  Line3DBindings::SetDepthWrite(Line3D* s, bool v) { if (s) s->depthWrite = v; }
int   Line3DBindings::GetRenderQueue(Line3D* s) { return s ? s->renderQueue : 0; }
void  Line3DBindings::SetRenderQueue(Line3D* s, int v) { if (s) s->renderQueue = v; }
bool  Line3DBindings::GetCastShadows(Line3D* s) { return s && s->castShadows; }
void  Line3DBindings::SetCastShadows(Line3D* s, bool v) { if (s) s->castShadows = v; }

int   Line3DBindings::PointCount(Line3D* s)    { return s ? (int)s->points.size() : 0; }
SVec3 Line3DBindings::GetPoint(Line3D* s, int i) { return (s && i >= 0 && i < (int)s->points.size()) ? SVec3(s->points[i]) : SVec3(); }
void  Line3DBindings::SetPoint(Line3D* s, int i, const SVec3& p) {
    if (!s || i < 0) return;
    if (i >= (int)s->points.size()) s->points.resize(i + 1);                   // setting past the end grows the line
    s->points[i] = TDWorld::Vector3(p.x, p.y, p.z);
}
void  Line3DBindings::AddPoint(Line3D* s, const SVec3& p) { if (s) s->points.push_back(TDWorld::Vector3(p.x, p.y, p.z)); }
void  Line3DBindings::RemovePoint(Line3D* s, int i) { if (s && i >= 0 && i < (int)s->points.size()) s->points.erase(s->points.begin() + i); }
void  Line3DBindings::ClearPoints(Line3D* s) { if (s) s->points.clear(); }
void  Line3DBindings::SetLine(Line3D* s, const SVec3& a, const SVec3& b) {
    if (!s) return;
    s->points.resize(2);                                                       // no allocation once it has two points
    s->points[0] = TDWorld::Vector3(a.x, a.y, a.z);
    s->points[1] = TDWorld::Vector3(b.x, b.y, b.z);
}
void  Line3DBindings::SetColor(Line3D* s, float r, float g, float b, float a) { if (s) { s->color[0] = r; s->color[1] = g; s->color[2] = b; s->color[3] = a; } }
void  Line3DBindings::SetEndColor(Line3D* s, float r, float g, float b, float a) { if (s) { s->endColor[0] = r; s->endColor[1] = g; s->endColor[2] = b; s->endColor[3] = a; } }
void  Line3DBindings::SetTexture(Line3D* s, const std::string& asset) {
    if (!s) return;
    strncpy(s->texture, asset.c_str(), sizeof(s->texture) - 1);
    s->texture[sizeof(s->texture) - 1] = 0;
    s->texResolved = false;                                                    // loaded by the renderer at the next draw
    s->texId = 0;
}
void  Line3DBindings::SetUVScale(Line3D* s, float u, float v) { if (s) { s->uvScale[0] = u; s->uvScale[1] = v; } }
void  Line3DBindings::SetUVOffset(Line3D* s, float u, float v) { if (s) { s->uvOffset[0] = u; s->uvOffset[1] = v; } }
