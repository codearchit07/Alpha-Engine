#pragma once
// Runtime/Line3DBindings.h - `Line3D : Node3D` (declaration for the script compiler: assets/api/Line3D.gs). `self` is the Line3D node.
#include <string>
#include "world/World.h"
#include "Vector3Bindings.h"
namespace Line3DBindings {
    // geometry
    float GetWidth(Line3D*);        void SetWidth(Line3D*, float);               // both ends (getter: the start)
    float GetStartWidth(Line3D*);   void SetStartWidth(Line3D*, float);
    float GetEndWidth(Line3D*);     void SetEndWidth(Line3D*, float);
    bool  GetLoop(Line3D*);         void SetLoop(Line3D*, bool);
    bool  GetWorldSpace(Line3D*);   void SetWorldSpace(Line3D*, bool);
    bool  GetSmooth(Line3D*);       void SetSmooth(Line3D*, bool);
    // appearance
    bool  GetGradient(Line3D*);     void SetGradient(Line3D*, bool);
    int   GetTextureMode(Line3D*);  void SetTextureMode(Line3D*, int);
    // rendering
    int   GetAlignment(Line3D*);    void SetAlignment(Line3D*, int);
    int   GetCapMode(Line3D*);      void SetCapMode(Line3D*, int);
    int   GetJoinMode(Line3D*);     void SetJoinMode(Line3D*, int);
    bool  GetVisible(Line3D*);      void SetVisible(Line3D*, bool);
    bool  GetAdditive(Line3D*);     void SetAdditive(Line3D*, bool);
    bool  GetDepthTest(Line3D*);    void SetDepthTest(Line3D*, bool);
    bool  GetDepthWrite(Line3D*);   void SetDepthWrite(Line3D*, bool);
    int   GetRenderQueue(Line3D*);  void SetRenderQueue(Line3D*, int);
    bool  GetCastShadows(Line3D*);  void SetCastShadows(Line3D*, bool);
    // points
    int   PointCount(Line3D*);
    SVec3 GetPoint(Line3D*, int index);
    void  SetPoint(Line3D*, int index, const SVec3& p);
    void  AddPoint(Line3D*, const SVec3& p);
    void  RemovePoint(Line3D*, int index);
    void  ClearPoints(Line3D*);
    void  SetLine(Line3D*, const SVec3& a, const SVec3& b);                  // exactly two points: the usual beam
    // colour / texture
    void  SetColor(Line3D*, float r, float g, float b, float a);
    void  SetEndColor(Line3D*, float r, float g, float b, float a);
    void  SetTexture(Line3D*, const std::string& asset);
    void  SetUVScale(Line3D*, float u, float v);
    void  SetUVOffset(Line3D*, float u, float v);
}
