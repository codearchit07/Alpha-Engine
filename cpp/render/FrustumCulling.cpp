// =============================================================================
// render/FrustumCulling.cpp  -  Frustum planes and the sphere-in-frustum test
// (split out of the old render/*.cpp; shared state: RenderInternal.h, public API: RenderAPI.h)
// =============================================================================
#include "render/RenderInternal.h"


// =============================================================================
// Frustum helpers
// =============================================================================
void API_extractFrustum(const float* vp, FrustumPlane pl[6]) {
    pl[0]={vp[3]+vp[0], vp[7]+vp[4], vp[11]+vp[8],  vp[15]+vp[12]}; // Left
    pl[1]={vp[3]-vp[0], vp[7]-vp[4], vp[11]-vp[8],  vp[15]-vp[12]}; // Right
    pl[2]={vp[3]+vp[1], vp[7]+vp[5], vp[11]+vp[9],  vp[15]+vp[13]}; // Bottom
    pl[3]={vp[3]-vp[1], vp[7]-vp[5], vp[11]-vp[9],  vp[15]-vp[13]}; // Top
    pl[4]={vp[3]+vp[2], vp[7]+vp[6], vp[11]+vp[10], vp[15]+vp[14]}; // Near
    pl[5]={vp[3]-vp[2], vp[7]-vp[6], vp[11]-vp[10], vp[15]-vp[14]}; // Far
    for(int i=0;i<6;i++){
        float len=sqrtf(pl[i].x*pl[i].x+pl[i].y*pl[i].y+pl[i].z*pl[i].z);
        if(len>1e-6f){pl[i].x/=len;pl[i].y/=len;pl[i].z/=len;pl[i].d/=len;}
    }
}
bool API_sphereInFrustum(const FrustumPlane* pl,float cx,float cy,float cz,float r){
    for(int i=0;i<6;i++)
        if(pl[i].x*cx+pl[i].y*cy+pl[i].z*cz+pl[i].d<-r) return false;
    return true;
}

