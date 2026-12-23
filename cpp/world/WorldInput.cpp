// =============================================================================
// world/WorldInput.cpp  -  Latched move / jump input, consumed by fixedUpdate
// (split out of the old world/*.cpp; shared state: WorldInternal.h, public API: World.h)
// =============================================================================
#include "world/WorldInternal.h"

namespace TDWorld {
// =============================================================================
// Player input  (latched, consumed by fixedUpdate)
// =============================================================================
void move(float nx, float ny, float nz) {
    gMoveNX=nx; gMoveNY=ny; gMoveNZ=nz; gMoveInputDirty=true;
    // Route to PlayerScript if the callback is registered (normal path)
    if (gMoveCallback) gMoveCallback(nx, nz, false);
}
void moveEx(float nx, float nz, bool sprint) {
    gMoveNX=nx; gMoveNY=0; gMoveNZ=nz; gMoveInputDirty=true;
    if (gMoveCallback) gMoveCallback(nx, nz, sprint);
}
void jump() {
    gJustJumped = true;
    // Route to PlayerScript if the callback is registered
    if (gJumpCallback) gJumpCallback();
}
}  // namespace TDWorld

