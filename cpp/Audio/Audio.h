#pragma once
// =============================================================================
// Audio/Audio.h  —  Thread-safe audio engine (v2)
// =============================================================================
//
// ── Architecture ──────────────────────────────────────────────────────────────
//
//  Game thread                 Audio service thread
//  ───────────                 ────────────────────
//  AUDIO.play(id)  ──SPSC──►  _processCmd(PLAY)  ──►  OpenSL ES
//  AUDIO.fadeIn()  ──SPSC──►  activates FadeJob
//                             _tickFades(dt)       updates SetVolumeLevel
//
//  OpenSL ES hardware thread  (OS-owned)
//  ──────────────────────────
//  loopBufferCallback re-enqueues PCM when the buffer drains.
//
//  All calls to the public API are non-blocking on the game thread.
//  They push an AudioCmd into a 256-slot SPSC ring buffer.
//  The audio service thread wakes every 10 ms, drains the queue, and executes
//  the commands using the thread-safe OpenSL ES engine (SL_ENGINEOPTION_THREADSAFE).
//
// ── New APIs over v1 ──────────────────────────────────────────────────────────
//  Sound categories  — per-group volume (MUSIC / SFX / VOICE / UI)
//  Fade in / out     — smooth linear or logarithmic fade over N seconds
//  Crossfade         — seamless music crossfade between two sounds
//  Duck / unduck     — auto-lower a category (e.g. SFX under dialogue)
//  Positional audio  — full listener transform, three rolloff modes
//  Pitch shift       — real-time PCM resampling (no SL_IID_PITCH dependency)
//  Async load        — decode WAV on service thread, callback on completion
//  Reverb zones      — software lowpass attenuation when inside a zone
//  Loop points       — per-sound loop start/end in samples
//  Channel queries   — full state snapshot per channel
//  pause/resume ch   — individual channel pause
//  preloadBatch      — load multiple sounds at once
// =============================================================================

#include <android/asset_manager.h>
#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <math.h>
#include <string>
#include <unordered_map>
#include <functional>
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include "foundation/ThreadSync.h"   // SPSCQueue

// ─────────────────────────────────────────────────────────────────────────────
// Constants
// ─────────────────────────────────────────────────────────────────────────────
static constexpr int kMaxChannels  = 24;   // simultaneous voices (was 16)
static constexpr int kMaxSounds    = 96;   // loaded sound slots  (was 64)
static constexpr int kAudioCmdQSz  = 256;  // SPSC queue depth (power of 2)

using SoundId = int;
static constexpr SoundId kInvalidSound = -1;

// ─────────────────────────────────────────────────────────────────────────────
// Sound category — for group volume + duck control
// ─────────────────────────────────────────────────────────────────────────────
enum class AudioCategory : uint8_t {
    MASTER = 0,
    MUSIC,
    SFX,
    VOICE,
    INTERFACE,
    _COUNT
};
static constexpr int kCatCount = (int)AudioCategory::_COUNT;

// ─────────────────────────────────────────────────────────────────────────────
// Rolloff mode for 3D positional sounds
// ─────────────────────────────────────────────────────────────────────────────
enum class RolloffMode : uint8_t {
    LINEAR,       // linear drop from refDist → maxDist
    INVERSE,      // physically-correct inverse-distance (default)
    LOGARITHMIC,  // logarithmic — natural-sounding for large spaces
};

// ─────────────────────────────────────────────────────────────────────────────
// ChannelState — returned by getChannelState()
// ─────────────────────────────────────────────────────────────────────────────
struct ChannelState {
    bool          active   = false;
    bool          looping  = false;
    bool          paused   = false;
    float         volume   = 0.f;   // effective linear volume (category × master)
    float         pan      = 0.f;   // -1 (left) … +1 (right)
    SoundId       soundId  = kInvalidSound;
    AudioCategory category = AudioCategory::SFX;
};

// ─────────────────────────────────────────────────────────────────────────────
// Async load callback — invoked on the audio service thread
// ─────────────────────────────────────────────────────────────────────────────
using LoadCallback = std::function<void(SoundId id, bool success)>;

// ─────────────────────────────────────────────────────────────────────────────
// AudioCmd — flat POD command pushed by game thread, executed by service thread
// ─────────────────────────────────────────────────────────────────────────────
enum class AudioCmdType : uint8_t {
    PLAY,           // play(id, vol, pitch, cat)
    PLAY_LOOPED,    // loop(id, vol, pitch, cat)
    PLAY_AT,        // playAt3D(id, wx,wy,wz, maxDist,refDist,vol,rolloff)
    PLAY_PITCHED,   // playPitched(id, pitch, vol, cat)
    STOP_CH,        // stopChannel(ch)
    STOP_SND,       // stop(id)
    STOP_ALL,
    PAUSE_CH,
    RESUME_CH,
    PAUSE_ALL,
    RESUME_ALL,
    SET_CH_VOL,     // setChannelVolume(ch, vol)
    SET_SND_VOL,    // setVolume(id, vol)
    SET_CAT_VOL,    // setCategoryVolume(cat, vol)
    SET_MASTER_VOL,
    FADE_IN,        // fadeIn(id, duration, targetVol, loop, cat)
    FADE_OUT,       // fadeOut(ch, duration)
    CROSSFADE,      // crossfade(fromCh, toId, duration, toVol, cat)
    DUCK,           // duck(cat, amount, fadeTime)
    UNDUCK,         // unduck(cat, fadeTime)
    LOAD_ASYNC,     // load async (path pointer + callback pointer)
    SET_LISTENER,   // setListenerTransform(pos, forward, up)
    SET_REVERB,     // setReverbZone(pos, radius, wet)
    CLEAR_REVERB,
};

struct AudioCmd {
    AudioCmdType type;
    SoundId      id       = kInvalidSound;
    int          channel  = -1;
    float        vol      = 1.f;
    float        pitch    = 1.f;
    float        duration = 0.f;
    float        x = 0.f, y = 0.f, z = 0.f;     // world pos or forward
    float        x2= 0.f, y2= 0.f, z2= 0.f;     // up vec or listener pos
    float        param    = 0.f;                  // maxDist, amount, radius, etc.
    float        param2   = 0.f;                  // refDist, wet, etc.
    AudioCategory category = AudioCategory::SFX;
    RolloffMode  rolloff  = RolloffMode::INVERSE;
    bool         loop     = false;

    // For LOAD_ASYNC — these pointers are stable for the duration of the call.
    const char*   pathPtr = nullptr;
    LoadCallback* cbPtr   = nullptr;
};

// ─────────────────────────────────────────────────────────────────────────────
// AudioSystem
// ─────────────────────────────────────────────────────────────────────────────
class AudioSystem {
public:
    static AudioSystem& get() { static AudioSystem inst; return inst; }

    // ── Init / destroy ────────────────────────────────────────────────────────
    bool init(AAssetManager* mgr);
    void destroy();

    // ── Synchronous load (call before game thread starts, or via postRenderCmd)
    SoundId load     (const char* assetPath,
                      AudioCategory cat  = AudioCategory::SFX);
    void    unload   (SoundId id);
    void    unloadAll();

    // Async load — callback fired on the audio service thread.
    // SAFE to call from the game thread while running.
    void loadAsync(const char* assetPath, LoadCallback cb,
                   AudioCategory cat = AudioCategory::SFX);

    // Load a batch synchronously (blocks caller until all are loaded).
    void preloadBatch(const char* const* paths, int count,
                      AudioCategory cat = AudioCategory::SFX);

    // ── Playback (all non-blocking — push to SPSC queue) ─────────────────────

    // Basic one-shot
    void play  (SoundId id, float vol = 1.f, float pitch = 1.f,
                AudioCategory cat = AudioCategory::SFX);

    // Looping — returns channel index (use to stop/fade later), or -1 on failure
    int  loop  (SoundId id, float vol = 1.f, float pitch = 1.f,
                AudioCategory cat = AudioCategory::SFX);

    // 3D positional one-shot
    void playAt3D(SoundId id,
                  float wx, float wy, float wz,
                  float maxDist = 40.f, float refDist = 1.f,
                  float vol     = 1.f,
                  RolloffMode rolloff = RolloffMode::INVERSE,
                  AudioCategory cat   = AudioCategory::SFX,
                  float pitch         = 1.f);

    // Software pitch-shifted playback
    void playPitched(SoundId id, float pitch,
                     float vol = 1.f,
                     AudioCategory cat = AudioCategory::SFX);

    // ── Fades ─────────────────────────────────────────────────────────────────

    // Fade in from silence over `duration` seconds.
    void fadeIn (SoundId id, float duration, float targetVol = 1.f,
                 bool loop = false, AudioCategory cat = AudioCategory::SFX);

    // Fade out an active channel over `duration` seconds, then stop it.
    void fadeOut(int channel, float duration);

    // Seamless crossfade: fade out fromChannel while fading in toId.
    void crossfade(int fromChannel, SoundId toId, float duration,
                   float toVol = 1.f,
                   AudioCategory cat = AudioCategory::MUSIC);

    // ── Duck / unduck ─────────────────────────────────────────────────────────
    // Duck lowers the category volume by `amount` (0–1) over `fadeTime` seconds.
    // Useful for lowering SFX/music during dialogue.
    void duck  (AudioCategory cat, float amount, float fadeTime = 0.3f);
    void unduck(AudioCategory cat,               float fadeTime = 0.3f);

    // ── Stop ──────────────────────────────────────────────────────────────────
    void stopChannel(int channel);
    void stop       (SoundId id);
    void stopAll    ();

    // ── Per-channel control ───────────────────────────────────────────────────
    void pauseChannel (int channel);
    void resumeChannel(int channel);
    void setChannelVolume(int channel, float vol);

    // ── Per-sound control ─────────────────────────────────────────────────────
    void setVolume(SoundId id, float vol);

    // ── Category volume ───────────────────────────────────────────────────────
    void  setCategoryVolume(AudioCategory cat, float vol);
    float getCategoryVolume(AudioCategory cat) const;

    // ── Master volume ─────────────────────────────────────────────────────────
    void  setMasterVolume(float v);
    float getMasterVolume() const { return masterVol_.load(); }

    // ── Global pause / resume / stop ─────────────────────────────────────────
    void pauseAll ();
    void resumeAll();
    void stopAll  (bool /*overload disambiguation*/) { stopAll(); }

    // ── 3D listener transform ─────────────────────────────────────────────────
    // Set the world-space listener position and orientation.
    // Called every frame from the camera update (game thread — non-blocking).
    void setListenerTransform(float px, float py, float pz,
                              float fx, float fy, float fz,   // forward
                              float ux, float uy, float uz);  // up

    // ── Reverb zones (software lowpass approximation) ─────────────────────────
    // When the listener is within `radius` metres of (x,y,z), all SFX channels
    // get a lowpass filter and `wet` amount of reverb-like tail volume.
    void setReverbZone(float x, float y, float z, float radius, float wet);

    // ── Query ─────────────────────────────────────────────────────────────────
    bool         isValid   (SoundId id)  const;
    AudioCategory categoryOf(SoundId id) const { return (id >= 0 && id < kMaxSounds) ? sounds_[id].category : AudioCategory::SFX; }
    bool         isPlaying (int channel) const;
    ChannelState getChannelState(int channel) const;

private:
    // ── Internal sound asset ──────────────────────────────────────────────────
    struct Sound {
        std::string   path;
        uint8_t*      pcm         = nullptr;
        uint32_t      pcmBytes    = 0;
        int           sampleRate  = 44100;
        int           channels    = 1;
        bool          loaded      = false;
        AudioCategory category    = AudioCategory::SFX;
        // Optional loop points (sample indices, 0 = full buffer)
        uint32_t      loopStartSample = 0;
        uint32_t      loopEndSample   = 0;
    };

    // ── Active voice ──────────────────────────────────────────────────────────
    struct Channel {
        SLObjectItf   playerObj  = nullptr;
        SLPlayItf     playItf   = nullptr;
        SLVolumeItf   volItf    = nullptr;
        SLAndroidSimpleBufferQueueItf bqItf = nullptr;
        SoundId       soundId   = kInvalidSound;
        AudioCategory category  = AudioCategory::SFX;
        bool          looping   = false;
        bool          active    = false;
        bool          paused_   = false;
        uint32_t      serial    = 0;        // start order: the lowest one is the oldest voice, the first to be stolen
        float         volume    = 1.f;   // base requested volume
        float         pan       = 0.f;   // -1..+1
        float         pitch     = 1.f;
        // Effective volume cache (recalculated when cat/master changes)
        float         effVol    = 1.f;
    };

    // ── Fade job ──────────────────────────────────────────────────────────────
    struct FadeJob {
        int   channel       = -1;
        float startVol      = 0.f;
        float endVol        = 0.f;
        float duration      = 1.f;
        float elapsed       = 0.f;
        bool  stopOnDone    = false;  // true for fade-out-then-stop
        bool  active        = false;
    };

    // ── Duck state ────────────────────────────────────────────────────────────
    struct DuckState {
        float targetMult = 1.f;   // 1.0 = normal, < 1.0 = ducked
        float currentMult= 1.f;
        float fadeSpeed  = 0.f;   // per second
    };

    // ── Reverb zone ───────────────────────────────────────────────────────────
    struct ReverbZone {
        float x, y, z, radius, wet;
    };

    // ── OpenSL ES engine ──────────────────────────────────────────────────────
    AAssetManager* mgr_          = nullptr;
    SLObjectItf    engineObj_    = nullptr;
    SLEngineItf    engineItf_    = nullptr;
    SLObjectItf    outputMixObj_ = nullptr;
    bool           initialised_  = false;

    Sound    sounds_  [kMaxSounds]   = {};
    Channel  channels_[kMaxChannels] = {};
    std::unordered_map<std::string, SoundId> pathCache_;

    // ── Volumes ───────────────────────────────────────────────────────────────
    std::atomic<float> masterVol_{1.f};
    float catVol_   [kCatCount] = {1.f,1.f,1.f,1.f,1.f};
    DuckState duck_ [kCatCount] = {};

    // ── Listener state ────────────────────────────────────────────────────────
    float listPx_=0,listPy_=0,listPz_=0;
    float listFx_=0,listFy_=0,listFz_=-1;
    float listUx_=0,listUy_=1,listUz_=0;

    // ── Reverb zones ──────────────────────────────────────────────────────────
    static constexpr int kMaxReverbZones = 8;
    ReverbZone reverbZones_[kMaxReverbZones] = {};
    int        reverbZoneCount_ = 0;

    // ── Active fades ──────────────────────────────────────────────────────────
    static constexpr int kMaxFades = kMaxChannels * 2;
    FadeJob fades_[kMaxFades] = {};

    // ── Service thread ────────────────────────────────────────────────────────
    std::thread               svcThread_;
    std::atomic<bool>         svcRunning_{false};
    std::mutex                svcMtx_;
    // Guards channels_ / sounds_: the service thread (commands, fades, reaping) and the game thread (loop(), load(), unload()) both change them.
    std::recursive_mutex      chMtx_;
    uint32_t                  serialCtr_ = 0;
    std::condition_variable   svcCv_;

    // SPSC command queue — game thread pushes, service thread pops.
    // Wrapped as uint8_t arrays because SPSCQueue requires trivially copyable T.
    // AudioCmd is trivially copyable (no virtual, no std::string members that
    // are active — pathPtr/cbPtr are raw pointers).
    SPSCQueue<AudioCmd, kAudioCmdQSz> cmdQueue_;

    void _serviceRun();
    void _processCmd(const AudioCmd& cmd);

    // ── Internal helpers (run on service thread) ──────────────────────────────
    bool       _decode      (const char* path, Sound& out);
    int        _acquire     (SoundId id, float vol, float pitch, bool loop, AudioCategory cat);
    void       _reapFinished();                    // frees voices whose one-shot buffer has played out
    void       _freeChannel (int ch);
    void       _applyVolume (int ch);   // re-applies vol×catVol×masterVol to channel
    float      _calcEffVol  (int ch) const;
    void       _reapplyAllVols();       // called when master/category changes
    SLmillibel _toMillibel  (float linear) const;

    int   _startFade(int ch, float fromVol, float toVol,
                     float duration, bool stopOnDone);
    void  _tickFades(float dt);
    void  _tickDucks(float dt);
    void  _tickReverb();

    float _calcRolloff(float dist, float refDist, float maxDist,
                       RolloffMode mode) const;
    float _calcPan    (float srcX, float srcZ) const;

    // Pitch-shifted PCM (caller must free returned buffer).
    static uint8_t* _resamplePitch(const uint8_t* pcm, uint32_t pcmBytes,
                                   int ch, float pitch, uint32_t* outBytes);

    void _push(const AudioCmd& cmd);   // non-blocking push + wake service thread
};

#define AUDIO AudioSystem::get()

// ── Thread.h must be visible from AudioCmd's perspective ──────────────────────
// (AudioCmd uses SPSCQueue from ThreadSync.h — already included above)
