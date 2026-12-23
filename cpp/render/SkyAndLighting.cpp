// =============================================================================
// render/SkyAndLighting.cpp  -  Skydome and the sun / fog lighting values
// (split out of the old render/*.cpp; shared state: RenderInternal.h, public API: RenderAPI.h)
// =============================================================================
#include "render/RenderInternal.h"


// =============================================================================
// Skydome (sphere, equirectangular)
// =============================================================================
void API_setSkybox(const char* equirectPng) {
    API_clearSkybox();
    if (!equirectPng || !equirectPng[0]) return;

    // DO NOT call API_loadTexture() here — it strips the directory prefix
    // ("Images/skyBox.jpeg" → "skyBox.jpeg") which causes AAssetManager_open
    // to fail because the asset lives in the "Images/" subdirectory.
    // Call TEXTURES.load() directly with the full path so both the APK open
    // and the disk-cache key use the exact path the asset was stored under.
    TextureEntry* e = TEXTURES.load(equirectPng, gAPIMgr);
    if (!e || !e->id) {
        LOGE("Skydome tex failed: '%s'", equirectPng);
        return;
    }
    gSkyTex = e->id;
    LOGI("Skydome tex loaded id=%u '%s' [%dx%d]", gSkyTex, equirectPng, e->width, e->height);
}

void API_clearSkybox() {
    // The sky texture belongs to the TextureCache (TEXTURES.load): deleting its GL name here left a cache entry with a DEAD id, so the next scene that
    // loaded the same file (lobby -> match) was handed that stale id and sampled nothing: a black sky. Only let go of our reference; the texture stays
    // resident in the cache and the next API_setSkybox() of the same file reuses it.
    if(gSkyTex){
        if(TextureEntry* e = TEXTURES.getById(gSkyTex)) TEXTURES.release(e->path.c_str());
        else glDeleteTextures(1,&gSkyTex);       // not a cache texture: ours to delete
        gSkyTex=0;
    }
}

void API_setLighting(float sdx, float sdy, float sdz,
                     float sr,  float sg,  float sb,
                     float ar,  float ag,  float ab,
                     float exposure,
                     float fr,  float fg,  float fb,
                     float fogDensity) {
    if(!API_gProg) return;
    glUseProgram(API_gProg);
    if(API_loc_uSunDir    >=0) glUniform3f(API_loc_uSunDir,    sdx, sdy, sdz);
    if(API_loc_uSunColor  >=0) glUniform3f(API_loc_uSunColor,  sr,  sg,  sb);
    if(API_loc_uAmbient   >=0) glUniform3f(API_loc_uAmbient,   ar,  ag,  ab);
    if(API_loc_uExposure  >=0) glUniform1f(API_loc_uExposure,  exposure);
    if(API_loc_uFogColor  >=0) glUniform3f(API_loc_uFogColor,  fr,  fg,  fb);
    if(API_loc_uFogDensity>=0) glUniform1f(API_loc_uFogDensity,fogDensity);
    LOGI("[Light] sun=(%.2f,%.2f,%.2f) exp=%.2f fog=%.3f",
         sdx,sdy,sdz, exposure, fogDensity);
}

