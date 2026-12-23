// =============================================================================
// world/WorldState.cpp  -  the shared world state (declared in WorldInternal.h)
// =============================================================================
#include "world/WorldInternal.h"

// Input bridge callbacks. Set by the app entry after PlayerScript is created; move() and jump() call them.
// NOTE: must be defined inside namespace TDWorld to match the extern declaration in World.h. Defining them at global
// scope gives _ZN7TDWorld13gMoveCallbackE vs ::gMoveCallback -> UnsatisfiedLinkError at load time.
namespace TDWorld {
void (*gMoveCallback)(float nx, float nz, bool sprint) = nullptr;
void (*gJumpCallback)()                                = nullptr;
float gScriptDt = FIXED_TIMESTEP;
}


// Definitions of the functions World.h declares (they were declared but never defined, so libmain.so failed to load with
// "cannot locate symbol _ZN7TDWorld21getInterpolationAlphaEv"). They live inside namespace TDWorld to match the declarations.
namespace TDWorld {
float getInterpolationAlpha() { return GetInterpolationAlpha(); }   // Collider.h: fixed-step accumulator alpha

}

namespace WorldInternal {

Node3D*  gNodes[MAX_NODES];  int gNodeCount = 0;
std::vector<Node3D*> gRetiredNodes;
Node3D*  gPlayerNode = nullptr;
Camera   gCameras[MAX_CAMERAS]; int gCameraCount = 0;
Node3D*  gCameraNode = nullptr;
Camera*  gActiveCam  = nullptr;
int      gW = 1, gH = 1;

float gMoveNX = 0.f, gMoveNY = 0.f, gMoveNZ = 0.f;
bool  gMoveInputDirty = false;

}
