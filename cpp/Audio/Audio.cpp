#include <vector>
#include <string>
// =============================================================================
// Audio/Audio.cpp  —  v2 implementation
// =============================================================================
#define TAG "Audio"
#include "Audio.h"
#include "OggDecoder.h"       // .ogg (Vorbis) support via Android's system decoder
#include "foundation/Log.h"
#include "io/FileSystem.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>   // strcasecmp
#include <math.h>
#include <chrono>
#include <sys/syscall.h>
#include <unistd.h>

static inline int tid() { return (int)syscall(SYS_gettid); }

using Ms = std::chrono::milliseconds;

// ═════════════════════════════════════════════════════════════════════════════
// WAV decoder (unchanged from v1, extended for loop-point parsing)
// ═════════════════════════════════════════════════════════════════════════════
namespace {

static uint8_t* decodeWav(const uint8_t* data, size_t dataSize,
                           int* outCh, int* outSR, uint32_t* outBytes,
                           uint32_t* outLoopStart = nullptr,
                           uint32_t* outLoopEnd   = nullptr)
{
    if (dataSize < 44) return nullptr;
    const uint8_t* p   = data;
    const uint8_t* end = data + dataSize;
    if (memcmp(p, "RIFF", 4) || memcmp(p + 8, "WAVE", 4)) return nullptr;
    p += 12;

    uint16_t audioFmt = 0, channels = 0, bitsPerSample = 0;
    uint32_t sampleRate = 0;
    const uint8_t* pcmData = nullptr; uint32_t pcmDataSz = 0;

    // Loop points from smpl chunk (standard WAV spec)
    uint32_t loopStart = 0, loopEnd = 0;

    while (p + 8 <= end) {
        char     id[4]; memcpy(id, p, 4);
        uint32_t sz;    memcpy(&sz, p + 4, 4);
        p += 8;
        const size_t room = (size_t)(end - p);
        const bool isData = !memcmp(id, "data", 4);
        if (sz > room) { if (isData) sz = (uint32_t)room; else break; }   // a truncated 'data' chunk (a bad header size) still plays what is there

        if (!memcmp(id, "fmt ", 4) && sz >= 16) {
            memcpy(&audioFmt,     p,      2);
            memcpy(&channels,     p + 2,  2);
            memcpy(&sampleRate,   p + 4,  4);
            memcpy(&bitsPerSample,p + 14, 2);
        } else if (!memcmp(id, "data", 4)) {
            pcmData = p; pcmDataSz = sz;
        } else if (!memcmp(id, "smpl", 4) && sz >= 36) {
            // smpl chunk: 7 uint32s header + loop records
            uint32_t numLoops = 0; memcpy(&numLoops, p + 28, 4);
            if (numLoops >= 1 && sz >= 60) {
                memcpy(&loopStart, p + 44, 4);
                memcpy(&loopEnd,   p + 48, 4);
            }
        }
        p += sz + (sz & 1);
    }

    if (!pcmData || (audioFmt != 1 && audioFmt != 0xFFFE)) return nullptr;     // 0xFFFE: WAVE_FORMAT_EXTENSIBLE with PCM samples
    if (channels > 2 || (bitsPerSample != 8 && bitsPerSample != 16)) return nullptr;
    if (!channels || !sampleRate) return nullptr;
    *outCh = channels; *outSR = (int)sampleRate;
    if (outLoopStart) *outLoopStart = loopStart;
    if (outLoopEnd)   *outLoopEnd   = loopEnd;

    if (bitsPerSample == 16) {
        pcmDataSz -= pcmDataSz % (2u * channels);                      // whole frames only: a half frame would play as a click
        if (!pcmDataSz) return nullptr;
        *outBytes = pcmDataSz;
        auto* out = (uint8_t*)malloc(pcmDataSz);
        memcpy(out, pcmData, pcmDataSz);
        return out;
    } else if (bitsPerSample == 8) {
        uint32_t frames = pcmDataSz - pcmDataSz % channels;
        if (!frames) return nullptr;
        *outBytes = frames * 2;
        auto* out = (int16_t*)malloc(*outBytes);
        for (uint32_t i = 0; i < frames; i++)
            out[i] = (int16_t)(((int)pcmData[i] - 128) << 8);
        return (uint8_t*)out;
    }
    return nullptr;
}

} // anonymous namespace

// ═════════════════════════════════════════════════════════════════════════════
// SL helper
// ═════════════════════════════════════════════════════════════════════════════
#define SL_CHECK(expr) do { \
    SLresult _r = (expr); \
    if (_r != SL_RESULT_SUCCESS) LOGE("OpenSL error %d  %s:%d",(int)_r,__FILE__,__LINE__); \
} while(0)

// Loop callback context (one per channel)
struct LoopCtx {
    SLAndroidSimpleBufferQueueItf bq  = nullptr;
    uint8_t*  pcm     = nullptr;
    uint32_t  pcmBytes = 0;
    bool      owned    = false;  // true if pcm was malloc'd by pitch resampler
};
static LoopCtx s_loopCtx[kMaxChannels];

static void loopCallback(SLAndroidSimpleBufferQueueItf bq, void* ctx) {
    auto* c = static_cast<LoopCtx*>(ctx);
    if (c && c->pcm && c->pcmBytes && (*bq)->Enqueue(bq, c->pcm, c->pcmBytes) != SL_RESULT_SUCCESS)
        LOGW("loop re-enqueue failed (the loop ends here)");
}

// ═════════════════════════════════════════════════════════════════════════════
// Init / destroy
// ═════════════════════════════════════════════════════════════════════════════
bool AudioSystem::init(AAssetManager* mgr) {
    if (initialised_) return true;
    mgr_ = mgr;

    // slCreateEngine is deprecated at API 30 but still functional.
    // AAudio (the replacement) requires API 26+ — out of our API 24 target.
    // Suppress the deprecation warning explicitly.
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wdeprecated-declarations"
    SLEngineOption opts[] = {{ SL_ENGINEOPTION_THREADSAFE, SL_BOOLEAN_TRUE }};
    SL_CHECK(slCreateEngine(&engineObj_, 1, opts, 0, nullptr, nullptr));
    #pragma clang diagnostic pop
    SL_CHECK((*engineObj_)->Realize(engineObj_, SL_BOOLEAN_FALSE));
    SL_CHECK((*engineObj_)->GetInterface(engineObj_, SL_IID_ENGINE, &engineItf_));
    SL_CHECK((*engineItf_)->CreateOutputMix(engineItf_, &outputMixObj_, 0, nullptr, nullptr));
    SL_CHECK((*outputMixObj_)->Realize(outputMixObj_, SL_BOOLEAN_FALSE));

    // Initialise category volumes
    for (int i = 0; i < kCatCount; i++) {
        catVol_[i]         = 1.f;
        duck_[i].currentMult = 1.f;
        duck_[i].targetMult  = 1.f;
        duck_[i].fadeSpeed   = 0.f;
    }

    // Start service thread
    svcRunning_.store(true, std::memory_order_release);
    svcThread_ = std::thread(&AudioSystem::_serviceRun, this);

    initialised_ = true;
    LOGI("AudioSystem v2 init OK  channels=%d  sounds=%d", kMaxChannels, kMaxSounds);
    return true;
}

void AudioSystem::destroy() {
    // Stop service thread first
    if (svcRunning_.load()) {
        svcRunning_.store(false, std::memory_order_release);
        svcCv_.notify_all();
        if (svcThread_.joinable()) svcThread_.join();
    }
    // Free all channels and sounds (now safe, service thread is dead)
    for (int i = 0; i < kMaxChannels; i++) _freeChannel(i);
    unloadAll();
    if (outputMixObj_) { (*outputMixObj_)->Destroy(outputMixObj_); outputMixObj_ = nullptr; }
    if (engineObj_)    { (*engineObj_)->Destroy(engineObj_);       engineObj_    = nullptr; }
    initialised_ = false;
    LOGI("AudioSystem destroyed");
}

// ═════════════════════════════════════════════════════════════════════════════
// Service thread
// ═════════════════════════════════════════════════════════════════════════════
void AudioSystem::_serviceRun() {
    LOGI("audio service thread started  tid=%d", tid());

    auto lastTime = std::chrono::steady_clock::now();

    while (svcRunning_.load(std::memory_order_acquire)) {

        // Wake on new commands or every 10 ms (for fade ticking)
        {
            std::unique_lock<std::mutex> lk(svcMtx_);
            svcCv_.wait_for(lk, Ms(10));
        }

        // ── Drain command queue ───────────────────────────────────────────────
        std::lock_guard<std::recursive_mutex> chLock(chMtx_);
        AudioCmd cmd;
        while (cmdQueue_.pop(cmd)) {
            _processCmd(cmd);
        }
        _reapFinished();

        // ── Tick time-based systems ───────────────────────────────────────────
        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - lastTime).count();
        lastTime = now;
        if (dt > 0.5f) dt = 0.5f;  // clamp after resume

        _tickFades(dt);
        _tickDucks(dt);
        _tickReverb();
    }

    LOGI("audio service thread exited");
}

void AudioSystem::_push(const AudioCmd& cmd) {
    if (!cmdQueue_.push(cmd)) {
        LOGW("audio cmd queue full — dropped cmd type=%d", (int)cmd.type);
        return;
    }
    svcCv_.notify_one();
}

// ═════════════════════════════════════════════════════════════════════════════
// Command processor (runs on service thread)
// ═════════════════════════════════════════════════════════════════════════════
void AudioSystem::_processCmd(const AudioCmd& c) {
    switch (c.type) {

    case AudioCmdType::PLAY:
    case AudioCmdType::PLAY_PITCHED:                           // one path: _acquire resamples whenever the pitch is not 1
        _acquire(c.id, c.vol, c.pitch, false, c.category);
        break;

    case AudioCmdType::PLAY_LOOPED:
        _acquire(c.id, c.vol, c.pitch, true, c.category);
        break;

    case AudioCmdType::PLAY_AT: {
        // 3D positional: calculate attenuation + pan from listener state
        float dx = c.x  - listPx_;
        float dy = c.y  - listPy_;
        float dz = c.z  - listPz_;
        float dist = sqrtf(dx*dx + dy*dy + dz*dz);
        float atten = _calcRolloff(dist, c.param2, c.param, c.rolloff);
        if (atten <= 0.f) break;
        int ch = _acquire(c.id, c.vol * atten, c.pitch > 0.f ? c.pitch : 1.f, false, c.category);
        if (ch < 0) break;
        float pan = _calcPan(c.x, c.z);
        channels_[ch].pan = pan;
        if (channels_[ch].volItf)
            (*channels_[ch].volItf)->SetStereoPosition(
                channels_[ch].volItf, (SLpermille)(pan * 1000.f));
        break;
    }

    case AudioCmdType::STOP_CH:     _freeChannel(c.channel); break;
    case AudioCmdType::STOP_SND:    stop(c.id);              break;
    case AudioCmdType::STOP_ALL:    stopAll();               break;

    case AudioCmdType::PAUSE_CH:
        if (c.channel >= 0 && c.channel < kMaxChannels) {
            Channel& ch = channels_[c.channel];
            if (ch.active && ch.playItf && !ch.paused_) {
                (*ch.playItf)->SetPlayState(ch.playItf, SL_PLAYSTATE_PAUSED);
                ch.paused_ = true;
            }
        } break;

    case AudioCmdType::RESUME_CH:
        if (c.channel >= 0 && c.channel < kMaxChannels) {
            Channel& ch = channels_[c.channel];
            if (ch.active && ch.playItf && ch.paused_) {
                (*ch.playItf)->SetPlayState(ch.playItf, SL_PLAYSTATE_PLAYING);
                ch.paused_ = false;
            }
        } break;

    case AudioCmdType::PAUSE_ALL:
        for (int i = 0; i < kMaxChannels; i++)
            if (channels_[i].active && channels_[i].playItf) {
                (*channels_[i].playItf)->SetPlayState(channels_[i].playItf, SL_PLAYSTATE_PAUSED);
                channels_[i].paused_ = true;
            } break;

    case AudioCmdType::RESUME_ALL:
        for (int i = 0; i < kMaxChannels; i++)
            if (channels_[i].active && channels_[i].playItf && channels_[i].paused_) {
                (*channels_[i].playItf)->SetPlayState(channels_[i].playItf, SL_PLAYSTATE_PLAYING);
                channels_[i].paused_ = false;
            } break;

    case AudioCmdType::SET_CH_VOL:
        if (c.channel >= 0 && c.channel < kMaxChannels) {
            channels_[c.channel].volume = c.vol;
            _applyVolume(c.channel);
        } break;

    case AudioCmdType::SET_SND_VOL:
        for (int i = 0; i < kMaxChannels; i++)
            if (channels_[i].active && channels_[i].soundId == c.id) {
                channels_[i].volume = c.vol;
                _applyVolume(i);
            } break;

    case AudioCmdType::SET_CAT_VOL: {
        int cat = (int)c.category;
        if (cat >= 0 && cat < kCatCount) {
            catVol_[cat] = c.vol;
            _reapplyAllVols();
        } break;
    }

    case AudioCmdType::SET_MASTER_VOL:
        masterVol_.store(c.vol, std::memory_order_relaxed);
        _reapplyAllVols();
        break;

    case AudioCmdType::FADE_IN: {
        int ch = _acquire(c.id, 0.f, c.pitch, c.loop, c.category);
        if (ch < 0) break;
        _startFade(ch, 0.f, c.vol, c.duration, false);
        break;
    }

    case AudioCmdType::FADE_OUT:
        if (c.channel >= 0 && c.channel < kMaxChannels && channels_[c.channel].active)
            _startFade(c.channel, channels_[c.channel].volume, 0.f, c.duration, true);
        break;

    case AudioCmdType::CROSSFADE: {
        // Fade out the old channel
        if (c.channel >= 0 && c.channel < kMaxChannels && channels_[c.channel].active)
            _startFade(c.channel, channels_[c.channel].volume, 0.f, c.duration, true);
        // Fade in new sound
        int newCh = _acquire(c.id, 0.f, 1.f, true, c.category);
        if (newCh >= 0) {
            _startFade(newCh, 0.f, c.vol, c.duration, false);
        }
        break;
    }

    case AudioCmdType::DUCK: {
        int cat = (int)c.category;
        if (cat >= 0 && cat < kCatCount) {
            duck_[cat].targetMult = 1.f - c.vol;   // c.vol = duck amount
            duck_[cat].fadeSpeed  = (c.duration > 0.f)
                                   ? (fabsf(duck_[cat].targetMult - duck_[cat].currentMult) / c.duration)
                                   : 999.f;
        } break;
    }

    case AudioCmdType::UNDUCK: {
        int cat = (int)c.category;
        if (cat >= 0 && cat < kCatCount) {
            duck_[cat].targetMult = 1.f;
            duck_[cat].fadeSpeed  = (c.duration > 0.f) ? (1.f / c.duration) : 999.f;
        } break;
    }

    case AudioCmdType::LOAD_ASYNC:
        if (c.pathPtr) {
            SoundId id = load(c.pathPtr);
            if (c.cbPtr) (*c.cbPtr)(id, id != kInvalidSound);
        } break;

    case AudioCmdType::SET_LISTENER:
        listPx_ = c.x;  listPy_ = c.y;  listPz_ = c.z;
        listFx_ = c.x2; listFy_ = c.y2; listFz_ = c.z2;
        listUx_ = c.param; listUy_ = c.param2; listUz_ = c.duration;
        break;

    case AudioCmdType::SET_REVERB:
        if (reverbZoneCount_ < kMaxReverbZones)
            reverbZones_[reverbZoneCount_++] = { c.x, c.y, c.z, c.param, c.param2 };
        break;

    case AudioCmdType::CLEAR_REVERB:
        reverbZoneCount_ = 0;
        break;

    default: break;
    }
}

// ═════════════════════════════════════════════════════════════════════════════
// Tick: fades, duck, reverb (service thread, ~10 ms period)
// ═════════════════════════════════════════════════════════════════════════════
void AudioSystem::_tickFades(float dt) {
    for (int i = 0; i < kMaxFades; i++) {
        FadeJob& f = fades_[i];
        if (!f.active) continue;
        f.elapsed += dt;
        float t = (f.duration > 0.f) ? (f.elapsed / f.duration) : 1.f;
        if (t >= 1.f) t = 1.f;
        float vol = f.startVol + (f.endVol - f.startVol) * t;
        if (f.channel >= 0 && f.channel < kMaxChannels && channels_[f.channel].active) {
            channels_[f.channel].volume = vol;
            _applyVolume(f.channel);
        }
        if (t >= 1.f) {
            if (f.stopOnDone) _freeChannel(f.channel);
            f.active = false;
        }
    }
}

void AudioSystem::_tickDucks(float dt) {
    bool anyChanged = false;
    for (int i = 0; i < kCatCount; i++) {
        DuckState& d = duck_[i];
        if (fabsf(d.currentMult - d.targetMult) < 0.001f) continue;
        float step = d.fadeSpeed * dt;
        if (d.currentMult < d.targetMult) {
            d.currentMult = fminf(d.currentMult + step, d.targetMult);
        } else {
            d.currentMult = fmaxf(d.currentMult - step, d.targetMult);
        }
        anyChanged = true;
    }
    if (anyChanged) _reapplyAllVols();
}

void AudioSystem::_tickReverb() {
    if (reverbZoneCount_ == 0) return;
    // Find closest reverb zone
    float maxWet = 0.f;
    for (int i = 0; i < reverbZoneCount_; i++) {
        const ReverbZone& z = reverbZones_[i];
        float dx = listPx_ - z.x, dy = listPy_ - z.y, dz = listPz_ - z.z;
        float dist = sqrtf(dx*dx + dy*dy + dz*dz);
        if (dist < z.radius) {
            float w = (1.f - dist / z.radius) * z.wet;
            if (w > maxWet) maxWet = w;
        }
    }
    // Apply reverb: reduce high-freq content by lowering SFX channel volumes
    // by a small amount (≈ presence cut).  Full convolution reverb would need
    // AAudio (API 26+) — this is a lightweight approximation.
    for (int i = 0; i < kMaxChannels; i++) {
        Channel& ch = channels_[i];
        if (!ch.active || ch.category == AudioCategory::MUSIC) continue;
        // wet reduces effective volume by up to 15% (subtle presence reduction)
        float reverbAttenuation = 1.f - (maxWet * 0.15f);
        if (ch.volItf) {
            float ev = _calcEffVol(i) * reverbAttenuation;
            (*ch.volItf)->SetVolumeLevel(ch.volItf, _toMillibel(ev));
        }
    }
}

// ═════════════════════════════════════════════════════════════════════════════
// Load
// ═════════════════════════════════════════════════════════════════════════════
SoundId AudioSystem::load(const char* assetPath, AudioCategory cat) {
    if (!initialised_ || !assetPath) return kInvalidSound;
    std::lock_guard<std::recursive_mutex> chLock(chMtx_);

    auto it = pathCache_.find(assetPath);
    if (it != pathCache_.end()) return it->second;

    SoundId id = kInvalidSound;
    for (int i = 0; i < kMaxSounds; i++) if (!sounds_[i].loaded) { id = i; break; }
    if (id == kInvalidSound) { LOGE("sound pool full"); return kInvalidSound; }

    if (!_decode(assetPath, sounds_[id])) return kInvalidSound;
    sounds_[id].path     = assetPath;
    sounds_[id].loaded   = true;
    sounds_[id].category = cat;
    pathCache_[assetPath] = id;
    LOGI("loaded '%s' id=%d  %u bytes  %dHz  %dch",
         assetPath, id, sounds_[id].pcmBytes, sounds_[id].sampleRate, sounds_[id].channels);
    return id;
}

void AudioSystem::unload(SoundId id) {
    std::lock_guard<std::recursive_mutex> chLock(chMtx_);
    if (!isValid(id)) return;
    // Free the voices NOW (not through the command queue): a voice still reading this buffer while it is freed is a use-after-free.
    for (int i = 0; i < kMaxChannels; i++) if (channels_[i].active && channels_[i].soundId == id) _freeChannel(i);
    free(sounds_[id].pcm);
    pathCache_.erase(sounds_[id].path);
    sounds_[id] = {};
}

void AudioSystem::unloadAll() {
    for (int i = 0; i < kMaxSounds; i++) if (sounds_[i].loaded) unload(i);
}

bool AudioSystem::_decode(const char* path, Sound& out) {
    AAsset* a = FileSystem::openAsset(path);
    if (!a) {
        // Log each missing asset once (several characters ask for the same sound).
        static std::vector<std::string> sReported;
        bool seen = false; for (const std::string& r : sReported) if (r == path) { seen = true; break; }
        if (!seen) { sReported.push_back(path); LOGE("asset not found: %s", path); }
        return false;
    }
    size_t sz = (size_t)AAsset_getLength(a);
    auto*  buf = (uint8_t*)malloc(sz ? sz : 1);
    const int got = buf ? AAsset_read(a, buf, sz) : -1;
    AAsset_close(a);
    if (!buf || got < 0 || (size_t)got != sz) { LOGE("read failed '%s'", path); free(buf); return false; }

    int ch = 0, sr = 0; uint32_t bytes = 0;
    uint32_t loopStart = 0, loopEnd = 0;
    uint8_t* pcm = nullptr;

    // Pick the decoder by extension. WAV first (cheapest, most common); .ogg
    // falls back to the system media decoder (see OggDecoder.h — no vendored
    // Vorbis decoder is built into this engine).
    size_t plen = strlen(path);
    bool isOgg = plen > 4 && (!strcasecmp(path + plen - 4, ".ogg"));
    if (isOgg) {
        pcm = OggDecoder::decode(buf, sz, &ch, &sr, &bytes);   // no loop points from .ogg (loopStart/End stay 0)
    } else {
        pcm = decodeWav(buf, sz, &ch, &sr, &bytes, &loopStart, &loopEnd);
        if (!pcm && plen > 4 && !strcasecmp(path + plen - 4, ".mp3"))
            LOGE("'%s': .mp3 is not supported — use .wav or .ogg", path);
    }
    free(buf);

    if (!pcm) { LOGE("decode failed '%s' — needs uncompressed PCM WAV or .ogg", path); return false; }
    out.pcm             = pcm;
    out.pcmBytes        = bytes;
    out.channels        = ch;
    out.sampleRate      = sr;
    out.loopStartSample = loopStart;
    out.loopEndSample   = loopEnd;
    return true;
}

// ═════════════════════════════════════════════════════════════════════════════
// Public API (game thread — all non-blocking)
// ═════════════════════════════════════════════════════════════════════════════
void AudioSystem::play(SoundId id, float vol, float pitch, AudioCategory cat) {
    _push({ AudioCmdType::PLAY, id, -1, vol, pitch, 0.f, 0,0,0,0,0,0,0,0, cat });
}
int AudioSystem::loop(SoundId id, float vol, float pitch, AudioCategory cat) {
    // loop() must return the channel index synchronously so callers can
    // later call stopChannel(ch) or fadeOut(ch).
    // We acquire the channel directly here (safe — called from game thread
    // before service thread could race; _acquire only touches channels_[]).
    // The service thread drains commands but never allocates channels itself
    // concurrently with this path — loop() bypasses the queue intentionally.
    std::lock_guard<std::recursive_mutex> chLock(chMtx_);   // the service thread allocates channels too
    if (!initialised_ || !isValid(id)) return -1;
    return _acquire(id, vol, pitch, true, cat);
}
void AudioSystem::playPitched(SoundId id, float pitch, float vol, AudioCategory cat) {
    AudioCmd cmd{}; cmd.type=AudioCmdType::PLAY_PITCHED; cmd.id=id; cmd.vol=vol;
    cmd.pitch=pitch; cmd.category=cat; _push(cmd);
}
void AudioSystem::playAt3D(SoundId id, float wx, float wy, float wz,
                            float maxDist, float refDist, float vol,
                            RolloffMode rolloff, AudioCategory cat, float pitch) {
    AudioCmd cmd{};
    cmd.type    = AudioCmdType::PLAY_AT;
    cmd.id      = id;  cmd.vol  = vol;
    cmd.x       = wx;  cmd.y    = wy;  cmd.z    = wz;
    cmd.param   = maxDist;  cmd.param2 = refDist;
    cmd.rolloff = rolloff;  cmd.category = cat;  cmd.pitch = pitch;
    _push(cmd);
}
void AudioSystem::fadeIn(SoundId id, float duration, float targetVol, bool loop, AudioCategory cat) {
    AudioCmd cmd{}; cmd.type=AudioCmdType::FADE_IN; cmd.id=id;
    cmd.vol=targetVol; cmd.duration=duration; cmd.loop=loop; cmd.category=cat; _push(cmd);
}
void AudioSystem::fadeOut(int channel, float duration) {
    AudioCmd cmd{}; cmd.type=AudioCmdType::FADE_OUT;
    cmd.channel=channel; cmd.duration=duration; _push(cmd);
}
void AudioSystem::crossfade(int fromCh, SoundId toId, float duration, float toVol, AudioCategory cat) {
    AudioCmd cmd{}; cmd.type=AudioCmdType::CROSSFADE;
    cmd.channel=fromCh; cmd.id=toId; cmd.duration=duration; cmd.vol=toVol; cmd.category=cat; _push(cmd);
}
void AudioSystem::duck(AudioCategory cat, float amount, float fadeTime) {
    AudioCmd cmd{}; cmd.type=AudioCmdType::DUCK; cmd.category=cat;
    cmd.vol=amount; cmd.duration=fadeTime; _push(cmd);
}
void AudioSystem::unduck(AudioCategory cat, float fadeTime) {
    AudioCmd cmd{}; cmd.type=AudioCmdType::UNDUCK; cmd.category=cat; cmd.duration=fadeTime; _push(cmd);
}
void AudioSystem::stopChannel(int ch) {
    AudioCmd cmd{}; cmd.type=AudioCmdType::STOP_CH; cmd.channel=ch; _push(cmd);
}
void AudioSystem::stop(SoundId id) {
    // For stop(SoundId) we iterate directly — needed synchronously during unload
    // This is safe because unload() is not called from game thread during play.
    for (int i = 0; i < kMaxChannels; i++)
        if (channels_[i].soundId == id) _freeChannel(i);
}
void AudioSystem::stopAll() {
    for (int i = 0; i < kMaxChannels; i++) _freeChannel(i);
}
void AudioSystem::pauseChannel(int ch) {
    AudioCmd cmd{}; cmd.type=AudioCmdType::PAUSE_CH; cmd.channel=ch; _push(cmd);
}
void AudioSystem::resumeChannel(int ch) {
    AudioCmd cmd{}; cmd.type=AudioCmdType::RESUME_CH; cmd.channel=ch; _push(cmd);
}
void AudioSystem::setChannelVolume(int ch, float vol) {
    AudioCmd cmd{}; cmd.type=AudioCmdType::SET_CH_VOL; cmd.channel=ch; cmd.vol=vol; _push(cmd);
}
void AudioSystem::setVolume(SoundId id, float vol) {
    AudioCmd cmd{}; cmd.type=AudioCmdType::SET_SND_VOL; cmd.id=id; cmd.vol=vol; _push(cmd);
}
void AudioSystem::setCategoryVolume(AudioCategory cat, float vol) {
    AudioCmd cmd{}; cmd.type=AudioCmdType::SET_CAT_VOL; cmd.category=cat; cmd.vol=vol; _push(cmd);
}
float AudioSystem::getCategoryVolume(AudioCategory cat) const {
    int i = (int)cat;
    return (i >= 0 && i < kCatCount) ? catVol_[i] : 0.f;
}
void AudioSystem::setMasterVolume(float v) {
    AudioCmd cmd{}; cmd.type=AudioCmdType::SET_MASTER_VOL;
    cmd.vol = (v < 0.f) ? 0.f : (v > 1.f ? 1.f : v); _push(cmd);
}
void AudioSystem::pauseAll()  { AudioCmd c{}; c.type=AudioCmdType::PAUSE_ALL;  _push(c); }
void AudioSystem::resumeAll() { AudioCmd c{}; c.type=AudioCmdType::RESUME_ALL; _push(c); }
void AudioSystem::setListenerTransform(float px,float py,float pz,
                                        float fx,float fy,float fz,
                                        float ux,float uy,float uz) {
    AudioCmd cmd{};
    cmd.type   = AudioCmdType::SET_LISTENER;
    cmd.x=px; cmd.y=py; cmd.z=pz;
    cmd.x2=fx; cmd.y2=fy; cmd.z2=fz;
    cmd.param=ux; cmd.param2=uy; cmd.duration=uz;
    _push(cmd);
}
void AudioSystem::setReverbZone(float x,float y,float z,float radius,float wet) {
    AudioCmd cmd{}; cmd.type=AudioCmdType::SET_REVERB;
    cmd.x=x; cmd.y=y; cmd.z=z; cmd.param=radius; cmd.param2=wet; _push(cmd);
}
void AudioSystem::loadAsync(const char* path, LoadCallback cb, AudioCategory cat) {
    // cb must stay alive until the service thread fires it.
    // Caller is responsible for lifetime — typically a static or heap-allocated cb.
    AudioCmd cmd{}; cmd.type=AudioCmdType::LOAD_ASYNC; cmd.category=cat;
    cmd.pathPtr = path;
    cmd.cbPtr   = new LoadCallback(std::move(cb));  // freed after invocation
    _push(cmd);
}
void AudioSystem::preloadBatch(const char* const* paths, int count, AudioCategory cat) {
    for (int i = 0; i < count; i++) load(paths[i], cat);
}

// ═════════════════════════════════════════════════════════════════════════════
// Query (thread-safe reads — atomic flags or const reads of stable data)
// ═════════════════════════════════════════════════════════════════════════════
bool AudioSystem::isValid(SoundId id) const {
    return id >= 0 && id < kMaxSounds && sounds_[id].loaded;
}
bool AudioSystem::isPlaying(int ch) const {
    return ch >= 0 && ch < kMaxChannels && channels_[ch].active;
}
ChannelState AudioSystem::getChannelState(int ch) const {
    ChannelState s;
    if (ch < 0 || ch >= kMaxChannels) return s;
    const Channel& c = channels_[ch];
    s.active   = c.active;
    s.looping  = c.looping;
    s.paused   = c.paused_;
    s.volume   = _calcEffVol(ch);
    s.pan      = c.pan;
    s.soundId  = c.soundId;
    s.category = c.category;
    return s;
}

// ═════════════════════════════════════════════════════════════════════════════
// Internal helpers (service thread)
// ═════════════════════════════════════════════════════════════════════════════
int AudioSystem::_acquire(SoundId id, float vol, float pitch, bool loop, AudioCategory cat) {
    if (!initialised_ || !isValid(id)) return -1;
    Sound& snd = sounds_[id];

    int ch = -1;
    for (int i = 0; i < kMaxChannels; i++) if (!channels_[i].active) { ch = i; break; }
    if (ch < 0) {
        // Steal the OLDEST non-looping, non-music voice
        uint32_t oldest = 0xFFFFFFFFu;
        for (int i = 0; i < kMaxChannels; i++)
            if (!channels_[i].looping && channels_[i].category != AudioCategory::MUSIC && channels_[i].serial < oldest)
                { oldest = channels_[i].serial; ch = i; }
    }
    if (ch < 0) { LOGW("all %d channels busy", kMaxChannels); return -1; }
    _freeChannel(ch);
    Channel& c = channels_[ch];

    // The pitch is real: the voice plays a resampled copy (owned by the channel, freed with it), never the shared buffer
    const uint8_t* pcmPtr = snd.pcm; uint32_t pcmBytes = snd.pcmBytes; bool owned = false;
    if (pitch > 0.f && fabsf(pitch - 1.f) >= 0.005f) {
        uint32_t nb = 0;
        uint8_t* rs = _resamplePitch(snd.pcm, snd.pcmBytes, snd.channels, pitch, &nb);
        if (rs) { pcmPtr = rs; pcmBytes = nb; owned = true; }
    }

    SLDataLocator_AndroidSimpleBufferQueue bqLoc = {SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE, 2};
    SLDataFormat_PCM fmt = {};
    fmt.formatType    = SL_DATAFORMAT_PCM;
    fmt.numChannels   = (SLuint32)snd.channels;
    fmt.samplesPerSec = (SLuint32)snd.sampleRate * 1000;
    fmt.bitsPerSample = SL_PCMSAMPLEFORMAT_FIXED_16;
    fmt.containerSize = SL_PCMSAMPLEFORMAT_FIXED_16;
    fmt.channelMask   = snd.channels == 2
                        ? (SL_SPEAKER_FRONT_LEFT | SL_SPEAKER_FRONT_RIGHT)
                        : SL_SPEAKER_FRONT_CENTER;
    fmt.endianness    = SL_BYTEORDER_LITTLEENDIAN;
    SLDataSource src  = { &bqLoc, &fmt };
    SLDataLocator_OutputMix outLoc = { SL_DATALOCATOR_OUTPUTMIX, outputMixObj_ };
    SLDataSink   sink = { &outLoc, nullptr };
    const SLInterfaceID ids[] = { SL_IID_BUFFERQUEUE, SL_IID_VOLUME };
    const SLboolean     req[] = { SL_BOOLEAN_TRUE,    SL_BOOLEAN_TRUE };

    if ((*engineItf_)->CreateAudioPlayer(engineItf_, &c.playerObj,
                                          &src, &sink, 2, ids, req) != SL_RESULT_SUCCESS) {
        LOGE("CreateAudioPlayer failed ch=%d id=%d", ch, id); c.playerObj = nullptr; if (owned) free((void*)pcmPtr); return -1;
    }
    if ((*c.playerObj)->Realize(c.playerObj, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS) {
        (*c.playerObj)->Destroy(c.playerObj); c.playerObj = nullptr; if (owned) free((void*)pcmPtr); return -1;
    }
    (*c.playerObj)->GetInterface(c.playerObj, SL_IID_PLAY,        &c.playItf);
    (*c.playerObj)->GetInterface(c.playerObj, SL_IID_BUFFERQUEUE, &c.bqItf);
    (*c.playerObj)->GetInterface(c.playerObj, SL_IID_VOLUME,      &c.volItf);

    s_loopCtx[ch] = { c.bqItf, const_cast<uint8_t*>(pcmPtr), pcmBytes, owned };
    if (loop) (*c.bqItf)->RegisterCallback(c.bqItf, loopCallback, &s_loopCtx[ch]);   // before the first Enqueue: the loop can never miss its end
    if ((*c.bqItf)->Enqueue(c.bqItf, pcmPtr, pcmBytes) != SL_RESULT_SUCCESS) {
        LOGE("Enqueue failed ch=%d id=%d", ch, id);
        _freeChannel(ch);                                   // destroys the player and frees the owned copy
        return -1;
    }

    c.soundId  = id;
    c.looping  = loop;
    c.active   = true;
    c.paused_  = false;
    c.volume   = vol;
    c.pitch    = pitch;
    c.category = cat;
    c.serial   = ++serialCtr_;

    _applyVolume(ch);
    (*c.playItf)->SetPlayState(c.playItf, SL_PLAYSTATE_PLAYING);
    return ch;
}

// A one-shot voice whose buffer has played out holds its OpenSL player until somebody reaps it; without this every voice stays 'active'
// for good, all kMaxChannels fill up, and every new sound then steals (cuts off) a voice that may still be playing.
void AudioSystem::_reapFinished() {
    for (int i = 0; i < kMaxChannels; i++) {
        Channel& c = channels_[i];
        if (!c.active || c.looping || c.paused_ || !c.bqItf) continue;
        SLAndroidSimpleBufferQueueState st = {};
        if ((*c.bqItf)->GetState(c.bqItf, &st) == SL_RESULT_SUCCESS && st.count == 0) _freeChannel(i);
    }
}

void AudioSystem::_freeChannel(int ch) {
    if (ch < 0 || ch >= kMaxChannels) return;
    Channel& c = channels_[ch];
    if (c.playerObj) {
        if (c.playItf) (*c.playItf)->SetPlayState(c.playItf, SL_PLAYSTATE_STOPPED);
        // BUG FIX (SIGSEGV in tid "AudioTrack", inside
        // android::CallbackProtector::enterCbIfOk / pthread_mutex_lock,
        // fault addr looked like poisoned/freed memory):
        //
        // SetPlayState(STOPPED) does not synchronously guarantee that an
        // already-dispatched buffer-queue completion callback won't still
        // fire on OpenSL ES's internal mixer thread. loopCallback() (see
        // top of this file) runs on THAT thread, not ours, and it re-enters
        // the buffer queue via (*bq)->Enqueue(bq, ...). If we go straight to
        // Destroy() while such a callback is in flight — which happens
        // constantly here because _acquire() calls _freeChannel() to steal
        // a channel for a brand new sound (e.g. rapid-fire gunshots reusing
        // channels every few frames) — the platform audio thread can end up
        // invoking our callback against a player object that is mid-teardown
        // or already destroyed. s_loopCtx[ch] is also about to be overwritten
        // by the *next* sound that reuses this channel index, so the stale
        // callback can end up firing against another sound's buffer queue.
        //
        // The fix (standard OpenSL ES teardown order): unregister the
        // buffer-queue callback FIRST, so no further callback can be
        // dispatched for this player, THEN stop, THEN destroy.
        if (c.bqItf) (*c.bqItf)->RegisterCallback(c.bqItf, nullptr, nullptr);
        (*c.playerObj)->Destroy(c.playerObj);
    }
    // Free pitch-shifted PCM buffer if owned
    if (s_loopCtx[ch].owned && s_loopCtx[ch].pcm) free(s_loopCtx[ch].pcm);
    s_loopCtx[ch] = {};
    c = {};
}

float AudioSystem::_calcEffVol(int ch) const {
    if (ch < 0 || ch >= kMaxChannels) return 0.f;
    const Channel& c = channels_[ch];
    int cat = (int)c.category;
    float cv  = (cat >= 0 && cat < kCatCount) ? catVol_[cat] : 1.f;
    float dm  = (cat >= 0 && cat < kCatCount) ? duck_[cat].currentMult : 1.f;
    float mv  = masterVol_.load(std::memory_order_relaxed);
    // Also factor in master category
    float masterCat = catVol_[(int)AudioCategory::MASTER];
    return c.volume * cv * dm * masterCat * mv;
}

void AudioSystem::_applyVolume(int ch) {
    if (ch < 0 || ch >= kMaxChannels) return;
    Channel& c = channels_[ch];
    if (!c.active || !c.volItf) return;
    (*c.volItf)->SetVolumeLevel(c.volItf, _toMillibel(_calcEffVol(ch)));
}

void AudioSystem::_reapplyAllVols() {
    for (int i = 0; i < kMaxChannels; i++)
        if (channels_[i].active) _applyVolume(i);
}

int AudioSystem::_startFade(int ch, float from, float to, float dur, bool stopOnDone) {
    // Find a free fade slot
    for (int i = 0; i < kMaxFades; i++) {
        if (!fades_[i].active) {
            fades_[i] = { ch, from, to, dur, 0.f, stopOnDone, true };
            return i;
        }
    }
    LOGW("fade pool full");
    return -1;
}

SLmillibel AudioSystem::_toMillibel(float linear) const {
    if (linear <= 0.f) return SL_MILLIBEL_MIN;
    if (linear >= 1.f) return 0;
    SLmillibel mb = (SLmillibel)(2000.f * log10f(linear));
    return (mb < SL_MILLIBEL_MIN) ? SL_MILLIBEL_MIN : mb;
}

float AudioSystem::_calcRolloff(float dist, float refDist, float maxDist, RolloffMode mode) const {
    if (dist <= refDist) return 1.f;
    if (dist >= maxDist) return 0.f;
    float t = (dist - refDist) / (maxDist - refDist);  // 0..1
    switch (mode) {
    case RolloffMode::LINEAR:      return 1.f - t;
    case RolloffMode::INVERSE:     return refDist / (refDist + t * (maxDist - refDist));
    case RolloffMode::LOGARITHMIC: return 1.f - log10f(1.f + t * 9.f) / log10f(10.f);
    default: return 1.f - t;
    }
}

float AudioSystem::_calcPan(float srcX, float srcZ) const {
    // Project world-space source onto listener's right axis
    // right = forward × up
    float rx = listFy_ * listUz_ - listFz_ * listUy_;
    float rz = listFz_ * listUx_ - listFx_ * listUz_;
    float len = sqrtf(rx*rx + rz*rz);
    if (len < 1e-5f) return 0.f;
    rx /= len; rz /= len;
    float dx = srcX - listPx_;
    float dz = srcZ - listPz_;
    float dist = sqrtf(dx*dx + dz*dz);
    if (dist < 1e-5f) return 0.f;
    float pan = (dx*rx + dz*rz) / dist;
    return fmaxf(-1.f, fminf(1.f, pan));
}

uint8_t* AudioSystem::_resamplePitch(const uint8_t* pcm, uint32_t pcmBytes,
                                      int ch, float pitch, uint32_t* outBytes) {
    if (pitch <= 0.f || fabsf(pitch - 1.f) < 0.005f) {
        // No pitch change — return a copy
        *outBytes = pcmBytes;
        uint8_t* out = (uint8_t*)malloc(pcmBytes);
        memcpy(out, pcm, pcmBytes);
        return out;
    }
    const auto* src = (const int16_t*)pcm;
    uint32_t srcFrames = pcmBytes / (uint32_t)(2 * ch);
    if (srcFrames == 0) return nullptr;
    uint32_t dstFrames = (uint32_t)((float)srcFrames / pitch);
    if (dstFrames == 0) return nullptr;
    *outBytes = dstFrames * 2 * (uint32_t)ch;
    auto* dst = (int16_t*)malloc(*outBytes);
    for (uint32_t i = 0; i < dstFrames; i++) {
        float  srcPos = (float)i * pitch;
        uint32_t s0   = (uint32_t)srcPos;
        float    frac = srcPos - (float)s0;
        uint32_t s1   = (s0 + 1 < srcFrames) ? s0 + 1 : srcFrames - 1;
        for (int c = 0; c < ch; c++) {
            float v0 = (float)src[s0 * ch + c];
            float v1 = (float)src[s1 * ch + c];
            dst[i * ch + c] = (int16_t)(v0 + frac * (v1 - v0));
        }
    }
    return (uint8_t*)dst;
}
