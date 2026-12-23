#pragma once
// =============================================================================
// animation/AnimStates.h  -  state key -> clip, nothing game-specific.
// A "state" is any string a script uses (animation.json rigs.<n>.states lists the clip candidates for it).
// If the rig has no mapping for a key, a clip literally called that is played. There is no list of states here:
// which states exist and when each plays (idle / walk / shoot ...) is script code (AnimStates.gs, Enemy.gs).
// =============================================================================
#include "animation/Animation3D.h"
#include "animation/AnimationData.h"
#include <cstring>

namespace AnimStates {

// The clip to play for `key` on this animator: the first animation.json candidate the character has, else a clip
// named `key`; nullptr if neither exists.
inline const char* resolve(const Anim3D::Animator* an, const char* key) {
    if (!an || !key || !*key) return nullptr;
    if (an->rigId >= 0)
        if (const std::vector<std::string>* names = AnimData::stateClips(an->rigId, key))
            for (const std::string& n : *names)
                if (Anim3D::findClip(const_cast<Anim3D::Animator*>(an), n.c_str()) >= 0) return n.c_str();
    if (Anim3D::findClip(const_cast<Anim3D::Animator*>(an), key) >= 0) return key;
    return nullptr;
}

inline bool play(Anim3D::Animator* an, const char* key, float fade) {
    const char* name = resolve(an, key);
    if (!name) return false;
    Anim3D::crossFade(an, name, fade);
    return true;
}

// Plays `key` only when it differs from the last state set this way on THIS animator. True = it changed.
inline bool setState(Anim3D::Animator* an, const char* key, float fade) {
    if (!an || !key) return false;
    if (!strncmp(an->stateName, key, sizeof an->stateName)) return false;
    if (!play(an, key, fade)) return false;      // no clip for this state (yet): do NOT remember it, the next call tries again
    strncpy(an->stateName, key, sizeof an->stateName - 1);
    an->stateName[sizeof an->stateName - 1] = 0;
    return true;
}

// Overlay layer of the state's clip (animation.json clip "layer"), -1 when it plays on the whole body.
inline int layerOf(Anim3D::Animator* an, const char* key, const char** outClip) {
    const char* name = resolve(an, key);
    if (!name) return -1;
    int idx = Anim3D::findClip(an, name);
    if (idx < 0 || an->clips[idx].layerIdx < 0) return -1;
    if (outClip) *outClip = name;
    return an->clips[idx].layerIdx;
}

// Plays the state's layered clip on its layer and fades every other layer out. False = the state is not layered.
inline bool playLayer(Anim3D::Animator* an, const char* key, float fade) {
    const char* clip = nullptr;
    int layer = layerOf(an, key, &clip);
    if (layer < 0) return false;
    Anim3D::playLayer(an, layer, clip, fade, 1.f, fade);
    for (int L = 0; L < Anim3D::MAX_ANIM_LAYERS; L++)
        if (L != layer && an->layers[L].configured) Anim3D::stopLayer(an, L, 0.15f);
    return true;
}

inline void stopLayers(Anim3D::Animator* an, float fade) {
    if (!an) return;
    for (int L = 0; L < Anim3D::MAX_ANIM_LAYERS; L++)
        if (an->layers[L].configured) Anim3D::stopLayer(an, L, fade);
}

} // namespace AnimStates
