#pragma once
// Runtime/Camera3DBindings.h - `Camera3D : Node3D` (declaration: assets/api/Camera3D.gs). The engine camera's VIEW values
// (Yaw, Pitch, Fov). Where the camera IS is the node's transform (a child of the player, local to it); the rig
// (follow, smoothing, collision, ADS, look input, lobby) is Camera.gs. `self` is the Camera3D node.
#include "world/World.h"
#include "Vector3Bindings.h"
namespace Camera3DBindings {
    float GetYaw  (Camera3D*);  void SetYaw  (Camera3D*, float radians);
    float GetPitch(Camera3D*);  void SetPitch(Camera3D*, float radians);
    float GetFov  (Camera3D*);  void SetFov  (Camera3D*, float radians);
    float GetRoll (Camera3D*);  void SetRoll (Camera3D*, float radians);   // the tilt about the view axis (recoil twitch)
    float GetAspect(Camera3D*);
    float GetEyeHeight(Camera3D*);   void SetEyeHeight(Camera3D*, float);     // <Camera3D alpha:eyeHeight / distance / rightOffset>
    float GetDistance(Camera3D*);    void SetDistance(Camera3D*, float);
    float GetRightOffset(Camera3D*); void SetRightOffset(Camera3D*, float);
    void  RotateBy(Camera3D*, float dYaw, float dPitch);
    SVec3 Forward (Camera3D*);
    void  Shake   (Camera3D*, float amount, float seconds);
    void  ShakeStep(Camera3D*, float dt);                                  // once per frame (Camera.gs)
}
