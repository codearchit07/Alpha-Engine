// =============================================================================
// world/WorldCamera.cpp  -  Camera entities, view values (yaw / pitch / fov / eye) and world -> screen projection
// (split out of the old world/*.cpp; shared state: WorldInternal.h, public API: World.h)
// =============================================================================
#include "world/WorldInternal.h"

namespace TDWorld {

// =============================================================================
// Camera API
// =============================================================================
Camera* createCamera(const char* name) {
    if (gCameraCount>=MAX_CAMERAS) { LOGE("MAX_CAMERAS"); return nullptr; }
    Camera* c=&gCameras[gCameraCount++]; memset(c,0,sizeof(Camera));
    strncpy(c->name,name,63);
    c->yaw=0.f; c->pitch=0.40f;
    c->fov         = gSettings.loaded ? gSettings.camera.fovDefault : 0.80f;
    c->eyeRadius   = gSettings.loaded ? gSettings.camera.eyeHeight * 0.0625f : 0.15f;
    c->eyeY=1.f;
    return c;
}
Camera* getActiveCamera()           { return gActiveCam; }
void setCameraFOV     (float f)      { if (!gActiveCam) return; if(f<0.1f)f=0.1f;if(f>2.8f)f=2.8f; gActiveCam->fov=f; }
int  getNodeCount()                  { return gNodeCount; }
Node3D* getNodeAt(int i)             { return (i>=0&&i<gNodeCount)?gNodes[i]:nullptr; }
void setCameraYaw     (float y)      { if (gActiveCam) gActiveCam->yaw=y; }
void setCameraRoll    (float r)      { if (gActiveCam) gActiveCam->roll=r; }
float getCameraRoll   ()             { return gActiveCam?gActiveCam->roll:0.f; }
void setCameraPitch   (float p)      { if (!gActiveCam) return; float mx=gSettings.camera.maxPitch, mn=gSettings.camera.minPitch; if(p>mx)p=mx;if(p<mn)p=mn; gActiveCam->pitch=p; }
void rotateCameraBy(float dYaw, float dPitch) {
    if (!gActiveCam) return;
    gActiveCam->yaw  +=dYaw;
    gActiveCam->pitch+=dPitch;
    if (gActiveCam->pitch>gSettings.camera.maxPitch) gActiveCam->pitch=gSettings.camera.maxPitch;
    if (gActiveCam->pitch<gSettings.camera.minPitch) gActiveCam->pitch=gSettings.camera.minPitch;

    // BUG FIX: applyAimAssist() used to also be called from here (once per
    // touch MOVE event). update() below already calls it exactly once per
    // simulation step, which is the right cadence for a steady "magnetic
    // drag" feel. Calling it again here made the assist fire once per touch
    // sample instead of once per simulation step — and touchscreens commonly
    // report move events at 120Hz+ while the sim runs at 60Hz, so during an
    // active drag the assist was firing roughly 2x as often as while holding
    // still. That's backwards: the moment the player is *most* actively
    // steering the crosshair is exactly when the assist should be weakest
    // relative to their input, not strongest. Removed — assist now runs at a
    // constant, drag-independent rate from update() only.

}
void rotate(float dYaw, float dPitch) { rotateCameraBy(dYaw,dPitch); }
float getCameraYaw()   { return gActiveCam?gActiveCam->yaw  :0.f; }
float getCameraPitch() { return gActiveCam?gActiveCam->pitch:0.f; }
float getAspectRatio() { return gH > 0 ? (float)gW / (float)gH : 16.f / 9.f; }
float getCameraFOV()   { return gActiveCam?gActiveCam->fov  :0.80f; }
void  getCameraEye(float& x,float& y,float& z) {
    if (gActiveCam){x=gActiveCam->eyeX;y=gActiveCam->eyeY;z=gActiveCam->eyeZ;}
    else {x=0.f;y=1.f;z=2.f;}
}

// worldToScreen — projects a world point to pixel screen coordinates.
// Mirrors matPerspective/matLookAt's exact math (math/MatrixMath.cpp) without
// needing the actual 4x4 matrices: build the same right/up/forward camera
// basis from yaw/pitch, transform the point into view space, then apply the
// same cot(fov/2) perspective scale matPerspective uses. Kept independent of
// the render-only matrices so it can be called safely from UI/gameplay code
// (e.g. damage-number popups) without depending on render-frame state.
bool worldToScreen(float wx, float wy, float wz,
                    float screenW, float screenH,
                    float& outX, float& outY)
{
    if (!gActiveCam || screenW <= 0.f || screenH <= 0.f) return false;
    Camera* cam = gActiveCam;
    float yaw = cam->yaw, pitch = cam->pitch;

    // cam->eyeX/Y/Z is the eye render() last drew (the Camera3D node's world position).
    const float ex = cam->eyeX, ey = cam->eyeY, ez = cam->eyeZ;

    // Forward/right/up — same basis as applyAimAssist()/matLookAt().
    float fwdX =  sinf(yaw) * cosf(pitch);
    float fwdY = -sinf(pitch);
    float fwdZ = -cosf(yaw) * cosf(pitch);

    float rx = -fwdZ, rz = fwdX;   // Right = Forward × WorldUp(0,1,0)
    float rlen = sqrtf(rx*rx + rz*rz);
    if (rlen < 1e-5f) return false;   // looking straight up/down
    rx /= rlen; rz /= rlen;
    const float ry = 0.f;

    float ux = ry*fwdZ - rz*fwdY;   // Up = Right × Forward
    float uy = rz*fwdX - rx*fwdZ;
    float uz = rx*fwdY - ry*fwdX;

    float dx = wx - ex, dy = wy - ey, dz = wz - ez;

    float viewX =  rx*dx + ry*dy + rz*dz;
    float viewY =  ux*dx + uy*dy + uz*dz;
    float viewZ = -(fwdX*dx + fwdY*dy + fwdZ*dz);   // negative = in front

    const float kNear = 0.1f;
    if (viewZ >= -kNear) return false;   // behind (or at) the near plane

    float fov    = (cam->fov > 0.05f && cam->fov < 3.5f) ? cam->fov : 0.80f;
    float s      = 1.0f / tanf(fov * 0.5f);
    float aspect = screenW / screenH;

    float ndcX = (viewX * s / aspect) / (-viewZ);
    float ndcY = (viewY * s)          / (-viewZ);

    outX = (ndcX * 0.5f + 0.5f) * screenW;
    outY = (1.0f - (ndcY * 0.5f + 0.5f)) * screenH;   // NDC +Y up → screen +Y down
    return true;
}

Camera* getActiveCameraRaw() { return gActiveCam; }
Node3D* getCameraNode()      { return gCameraNode; }
}  // namespace TDWorld

