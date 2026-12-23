#pragma once
// =============================================================================
// scripts/GameAPI.h  —  The one include. The only include.
// =============================================================================
//   #include "GameAPI.h"
//
// All engine systems through one clean, readable API.
// The heavy implementation lives elsewhere; this is what your scripts see.
// =============================================================================

#include "world/World.h"
#include "world/World.h"   // Character3D/Mesh3D facades — see migration note there
#include "Runtime/NodeScript.h"
#include "Audio/Audio.h"
#include "engine/Timer.h"
#include <thread>
#include "core/DirtyFlag.h"
#include "math/Vectors.h"
#include "nodes/Transform.h"
#include <functional>
#include <atomic>
#include <cstdlib>
#include <cmath>
#include <android/log.h>

// =============================================================================
//  LOG
// =============================================================================
#define Log(fmt, ...)      __android_log_print(ANDROID_LOG_DEBUG,"GAME","[%s:%d] " fmt,__FUNCTION__,__LINE__,##__VA_ARGS__)
#define LogWarn(fmt, ...)  __android_log_print(ANDROID_LOG_WARN, "GAME","[%s:%d] " fmt,__FUNCTION__,__LINE__,##__VA_ARGS__)
#define LogError(fmt, ...) __android_log_print(ANDROID_LOG_ERROR,"GAME","[%s:%d] " fmt,__FUNCTION__,__LINE__,##__VA_ARGS__)

// =============================================================================
//  SOUND
// =============================================================================
struct SoundChannel {
    int id = -1;
    bool  IsPlaying()    const { return id >= 0 && AUDIO.isPlaying(id); }
    void  Stop()               { if (id >= 0) { AUDIO.stopChannel(id); id = -1; } }
    void  FadeOut(float dur)   { if (id >= 0) { AUDIO.fadeOut(id, dur); id = -1; } }
    void  Pause()              { if (id >= 0)   AUDIO.pauseChannel(id);  }
    void  Resume()             { if (id >= 0)   AUDIO.resumeChannel(id); }
    void  SetVolume(float v)   { if (id >= 0)   AUDIO.setChannelVolume(id, v); }
    static const SoundChannel None;
};
inline const SoundChannel SoundChannel::None = {-1};

struct Sound {
    SoundId       _id  = kInvalidSound;
    AudioCategory _cat = AudioCategory::SFX;
    float _vol   = 1.f;
    float _pitch = 1.f;

    bool IsLoaded() const { return AUDIO.isValid(_id); }

    // ── Load ──────────────────────────────────────────────────────────────────
    static Sound Load     (const char* path) { return { AUDIO.load(path, AudioCategory::SFX),       AudioCategory::SFX       }; }
    static Sound LoadUI   (const char* path) { return { AUDIO.load(path, AudioCategory::INTERFACE), AudioCategory::INTERFACE }; }
    static Sound LoadVoice(const char* path) { return { AUDIO.load(path, AudioCategory::VOICE),     AudioCategory::VOICE     }; }

    // ── Play (volume/pitch arguments multiply the cue's own values) ───────────
    void Play()                       const { AUDIO.play(_id, _vol, _pitch, _cat); }
    void Play(float vol)              const { AUDIO.play(_id, vol * _vol, _pitch, _cat); }
    void Play(float vol, float pitch) const { AUDIO.play(_id, vol * _vol, pitch * _pitch, _cat); }

    // Natural-sounding — small random pitch so repeated calls never sound identical
    void PlayVaried(float vol = 1.f, float variance = 0.05f) const {
        float pitch = _pitch * ((1.f - variance) + (rand() % 100) / 100.f * (variance * 2.f));
        AUDIO.play(_id, vol * _vol, pitch, _cat);
    }

    // 3D positional — volume falls off with distance
    void PlayAt(TDWorld::Vector3 pos, float range = 30.f, float vol = 1.f) const {
        AUDIO.playAt3D(_id, pos.x, pos.y, pos.z,
                       range, _pitch, vol * _vol, RolloffMode::INVERSE, _cat);
    }

    // Loop — returns a handle so you can stop/fade it later
    SoundChannel Loop(float vol = 1.f, float pitch = 1.f) const {
        return { AUDIO.loop(_id, vol * _vol, pitch * _pitch, _cat) };
    }

    // Fade in from silence, looping
    void FadeIn(float duration, float targetVol = 1.f) const {
        AUDIO.fadeIn(_id, duration, targetVol * _vol, true, _cat);
    }

    // Stop all playing instances of this sound
    void Stop() const { AUDIO.stop(_id); }
};

// =============================================================================
//  MUSIC
// =============================================================================
namespace Music {
    namespace _impl {
        inline SoundId& activeId() { static SoundId v = kInvalidSound; return v; }
        inline int&     activeCh() { static int      v = -1;           return v; }
    }

    inline void Play(const char* path, float vol = 0.8f) {
        SoundId id = AUDIO.load(path, AudioCategory::MUSIC);
        if (_impl::activeCh() >= 0) AUDIO.stopChannel(_impl::activeCh());
        _impl::activeCh() = AUDIO.loop(id, vol, 1.f, AudioCategory::MUSIC);
        _impl::activeId() = id;
    }

    inline void FadeTo(const char* path, float duration = 2.f, float vol = 0.8f) {
        SoundId newId = AUDIO.load(path, AudioCategory::MUSIC);
        if (_impl::activeCh() >= 0) {
            AUDIO.crossfade(_impl::activeCh(), newId, duration, vol, AudioCategory::MUSIC);
            _impl::activeCh() = -1;
        } else {
            AUDIO.fadeIn(newId, duration, vol, true, AudioCategory::MUSIC);
        }
        _impl::activeId() = newId;
    }

    inline void Stop(float fadeTime = 1.f) {
        if (_impl::activeCh() >= 0) {
            AUDIO.fadeOut(_impl::activeCh(), fadeTime);
            _impl::activeCh() = -1;
        }
        _impl::activeId() = kInvalidSound;
    }

    inline void SetVolume(float v) { AUDIO.setCategoryVolume(AudioCategory::MUSIC, v); }
    inline void Duck  (float amt = 0.5f, float t = 0.3f) { AUDIO.duck  (AudioCategory::MUSIC, amt, t); }
    inline void Unduck(float t = 0.3f)                   { AUDIO.unduck(AudioCategory::MUSIC, t);      }
    inline void Pause ()  { AUDIO.pauseChannel (_impl::activeCh()); }
    inline void Resume()  { AUDIO.resumeChannel(_impl::activeCh()); }
}

// =============================================================================
//  VOLUME
// =============================================================================
namespace Volume {
    inline void Master(float v) { AUDIO.setMasterVolume(v); }
    inline void SFX   (float v) { AUDIO.setCategoryVolume(AudioCategory::SFX,       v); }
    inline void Music (float v) { AUDIO.setCategoryVolume(AudioCategory::MUSIC,     v); }
    inline void Voice (float v) { AUDIO.setCategoryVolume(AudioCategory::VOICE,     v); }
    // FIX: renamed from UI() — avoids collision with #define UI UISystem::get()
    inline void Interface(float v) { AUDIO.setCategoryVolume(AudioCategory::INTERFACE, v); }
    inline float GetMaster() { return AUDIO.getMasterVolume(); }
    inline float GetMusic()  { return AUDIO.getCategoryVolume(AudioCategory::MUSIC); }
    inline float GetSFX()    { return AUDIO.getCategoryVolume(AudioCategory::SFX);   }
}

// =============================================================================
//  DELAY
//  FIX: TimerManager uses .once() not .after()
// =============================================================================
inline TimerHandle Delay(float seconds, std::function<void()> fn) {
    return TIMERS.once(seconds, std::move(fn));
}

// =============================================================================
//  Cam  (FIX: renamed from Camera — collides with struct Camera in world/World.h)
//
//  Use Cam:: in your scripts:
//    Cam::Shake(0.5f, 0.3f);
//    Cam::SetFOV(0.80f);
//    Cam::UpdateAudioListener();
// =============================================================================
namespace Cam {
    namespace _impl {
        inline float& _shakeDur()    { static float v = 0.f;    return v; }
        inline float& _shakeIntens() { static float v = 0.f;    return v; }
        inline float& _baseFOV()     { static float v = 0.80f;  return v; }
    }

    // Read
    inline TDWorld::Vector3 Position() {
        float x, y, z;
        TDWorld::getCameraEye(x, y, z);
        return {x, y, z};
    }
    inline TDWorld::Vector3 Forward() {
        float yaw   = TDWorld::getCameraYaw();
        float pitch = TDWorld::getCameraPitch();
        return { sinf(yaw)*cosf(pitch),
                 sinf(pitch),
                -cosf(yaw)*cosf(pitch) };
    }
    inline float FOV()   { return TDWorld::getCameraFOV();   }
    inline float Yaw()   { return TDWorld::getCameraYaw();   }
    inline float Pitch() { return TDWorld::getCameraPitch(); }

    // Control
    inline void Rotate    (float dY, float dP)  { TDWorld::rotateCameraBy(dY, dP);     }
    inline void SetFOV    (float radians)        { TDWorld::setCameraFOV(radians);       }
    inline void SetBaseFOV(float radians)        { _impl::_baseFOV() = radians;          }
    inline void ResetFOV  ()                     { TDWorld::setCameraFOV(_impl::_baseFOV()); }

    // Shake — set by any script; consumed + applied by CameraScript::LateUpdate
    inline void  Shake(float intensity = 0.5f, float duration = 0.3f) {
        _impl::_shakeIntens() = intensity;
        _impl::_shakeDur()    = duration;
    }
    // Exposed so CameraScript can read and decrement them
    inline float& ShakeTimer()     { return _impl::_shakeDur();    }
    inline float& ShakeIntensity() { return _impl::_shakeIntens(); }

    // Update 3D audio listener — call every LateUpdate from CameraScript
    inline void UpdateAudioListener() {
        TDWorld::Vector3 pos = Position();
        TDWorld::Vector3 fwd = Forward();
        AUDIO.setListenerTransform(
            pos.x, pos.y, pos.z,
            fwd.x, fwd.y, fwd.z,
            0.f, 1.f, 0.f);
    }
}

// =============================================================================
//  Convenience aliases — write Vector3 instead of TDWorld::Vector3 in scripts
// =============================================================================
using TDWorld::Vector3;
using TDWorld::Vector2;
using TDWorld::RaycastHit;

// =============================================================================
//  Utility macros
// =============================================================================
#define CLAMP(v, lo, hi)   ((v)<(lo)?(lo):(v)>(hi)?(hi):(v))
#define CLAMP01(v)          CLAMP(v, 0.f, 1.f)
#define LERP(a, b, t)       ((a)+((b)-(a))*(t))
#define ABS(x)              ((x)<0?-(x):(x))
#define GUARD(ptr)          do{ if(!(ptr)) return;       }while(0)
#define GUARD_V(ptr, val)   do{ if(!(ptr)) return (val); }while(0)
