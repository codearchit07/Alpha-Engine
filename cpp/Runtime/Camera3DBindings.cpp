// Runtime/Camera3DBindings.cpp
#include "Camera3DBindings.h"
#include "foundation/EngineSettings.h"   // gSettings.camera: the <Camera3D> element's alpha: values
#include "scripts/PlayerCommon.h"   // Cam::, CLAMP01, ScriptUtils::cameraForwardDir

namespace { float gShakeClock = 0.f; }   // ShakeStep phase

float Camera3DBindings::GetYaw(Camera3D*)   { return TDWorld::getCameraYaw(); }
void  Camera3DBindings::SetYaw(Camera3D*, float v)   { TDWorld::setCameraYaw(v); }
float Camera3DBindings::GetPitch(Camera3D*) { return TDWorld::getCameraPitch(); }
void  Camera3DBindings::SetPitch(Camera3D*, float v) { TDWorld::setCameraPitch(v); }
float Camera3DBindings::GetFov(Camera3D*)   { return TDWorld::getCameraFOV(); }
void  Camera3DBindings::SetFov(Camera3D*, float v)   { TDWorld::setCameraFOV(v); }
float Camera3DBindings::GetRoll(Camera3D*)  { return TDWorld::getCameraRoll(); }
void  Camera3DBindings::SetRoll(Camera3D*, float v)  { TDWorld::setCameraRoll(v); }
float Camera3DBindings::GetEyeHeight(Camera3D*)   { return gSettings.camera.eyeHeight; }
void  Camera3DBindings::SetEyeHeight(Camera3D*, float v)   { gSettings.camera.eyeHeight = v; }
float Camera3DBindings::GetDistance(Camera3D*)    { return gSettings.camera.distance; }
void  Camera3DBindings::SetDistance(Camera3D*, float v)    { gSettings.camera.distance = v; }
float Camera3DBindings::GetRightOffset(Camera3D*) { return gSettings.camera.rightOffset; }
void  Camera3DBindings::SetRightOffset(Camera3D*, float v) { gSettings.camera.rightOffset = v; }
float Camera3DBindings::GetAspect(Camera3D*) { return TDWorld::getAspectRatio(); }
void  Camera3DBindings::RotateBy(Camera3D*, float dYaw, float dPitch) { TDWorld::rotateCameraBy(dYaw, dPitch); }
SVec3 Camera3DBindings::Forward(Camera3D*) {
    Camera* k = TDWorld::getActiveCameraRaw();
    return SVec3(k ? ScriptUtils::cameraForwardDir(k->yaw, k->pitch) : TDWorld::Vector3(0, 0, -1));
}
void  Camera3DBindings::Shake(Camera3D*, float amount, float seconds) { Cam::Shake(amount, seconds); }
void  Camera3DBindings::ShakeStep(Camera3D*, float dt) {
    float& dur = Cam::ShakeTimer(); float& intens = Cam::ShakeIntensity();
    if (dur <= 0.f) { gShakeClock = 0.f; return; }
    dur -= dt; gShakeClock += dt;
    float mag = intens * CLAMP01(dur);
    Cam::Rotate(sinf(gShakeClock * 47.3f) * mag * dt, sinf(gShakeClock * 31.7f) * mag * dt);
    if (dur <= 0.f) gShakeClock = 0.f;
}
