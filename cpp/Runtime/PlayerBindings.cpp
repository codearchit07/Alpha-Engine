// =============================================================================
// Runtime/PlayerBindings.cpp — the engine primitives a GScript player controller
// needs. This REPLACES the native scripts/PlayerScript.h: all player *logic*
// (input -> velocity, gravity, jump, grounded state, fire timing, animation
// state, footsteps, damage/death) now lives in assets/scripts/PlayerMover.gs.
// What stays native is only what a script cannot do itself:
//
//   Physics.MoveCharacter(node, delta, gravityPass) -> bool   swept capsule move
//   Physics.PushOut(node) -> bool                             depenetrate (mesh + box colliders)
//   Physics.GroundDistance(node, maxDist, stepUp) -> float    THE grounded query (see world/World.h)
//   (Input.Fire()/Aim() are gone: scripts read GetComponent<Joystick>("fireJoy").Held and GetComponent<Button>("btn-scope").On)
//   Weapon.Equip(i) Count() Index() Name() Rof() FireDelay()  Spread(dir) PlayFireSound()  BulletSpeed() Range()
//   Audio.Play(file, vol, pitch, variance)  Audio.PlayAt(file, pos, range, vol, pitch, variance)  Audio.StartLoop/StopLoop(file)  Audio.UpdateListener()  Audio.StopMusic(fade)
//   Anim.Play / PlayOnce / SetState(node, state, fade)  HasLayer / PlayLayer / StopLayers  SetSpeed   (state keys: animation.json)
//   (There is no "Game" API: game rules live in scripts and reach each other through GetComponent<>() / Session.)
//   Node3D.SetGrounded(bool)
// =============================================================================
#include "engine/Prefs.h"
#include "ScriptBindings.h"
#include "ScriptAPI.h"
#include "foundation/EngineSettings.h"

#include "scripts/GameAPI.h"
#include "world/World.h"
#include "world/World.h"
#include "NodeScript.h"
#include "ScriptSystem.h"
#include "world/World.h"
#include "world/World.h"
#include "scripts/ScriptUtils.h"
#include "foundation/RuntimeState.h"
#include "foundation/Log.h"
#include "scripts/ScriptUtils.h"
#include "animation/AnimStates.h"

#include <cmath>
#include <cstring>
#include <map>
#include <string>

#undef  TAG
#define TAG "PlayerAPI"
#include "foundation/Log.h"

namespace {

using ScriptAPI::Type;
using ScriptAPI::Call;
using ScriptAPI::Vec3;

TDWorld::Vector3 tv(const Vec3& v) { return TDWorld::Vector3(v.x, v.y, v.z); }

// ── Sound files ─────────────────────────────────────────────────────────────
// A script names the audio FILE it wants: a path under assets/ ("audio/jump.wav", "voice/enemy_hurt.wav") or a bare file name
// ("jump", "jump.wav"), which is looked up in audio/, sounds/ and voice/ (.wav then .ogg). A "voice/" file plays on the voice
// channel, anything else as a sound effect. An empty name plays nothing. Each file is decoded once and cached (also when it is missing).
std::map<std::string, SoundId>& soundCache() { static std::map<std::string, SoundId> m; return m; }

AudioCategory categoryOf(const std::string& path) { return path.compare(0, 6, "voice/") == 0 ? AudioCategory::VOICE : AudioCategory::SFX; }

SoundId soundFile(const std::string& name, AudioCategory forced = AudioCategory::SFX, bool useForced = false) {
    if (name.empty()) return kInvalidSound;
    const std::string key = name + (useForced ? "#m" : "");
    auto& m = soundCache();
    auto it = m.find(key);
    if (it != m.end()) return it->second;
    SoundId id = kInvalidSound;
    if (name.find('.') != std::string::npos || name.find('/') != std::string::npos) {
        id = AUDIO.load(name.c_str(), useForced ? forced : categoryOf(name));
    } else {
        static const char* dirs[] = {"audio/", "sounds/", "voice/"};
        static const char* exts[] = {".wav", ".ogg"};
        for (const char* d : dirs) for (const char* e : exts) {
            const std::string path = std::string(d) + name + e;
            id = AUDIO.load(path.c_str(), useForced ? forced : categoryOf(path));
            if (id != kInvalidSound) break;
        }
    }
    if (id == kInvalidSound) LOGW("Audio: no sound file '%s'", name.c_str());
    m[key] = id;
    return id;
}

float variedPitch(float pitch, float variance) {
    if (pitch <= 0.f) pitch = 1.f;
    if (variance > 0.f) pitch += ((rand() % 200) / 100.f - 1.f) * variance;
    return pitch;
}

std::map<std::string, int>& loopChannels() { static std::map<std::string, int> m; return m; }   // file -> its looping channel

void registerAll() {
    // ── Physics ───────────────────────────────────────────────────────────────

    // ── Input ─────────────────────────────────────────────────────────────────

    // Audio.Play(file, volume, pitch, pitchVariance): a one-shot, 2D
    ScriptAPI::BindStatic("Audio", "Play", Type::Void, {{Type::String, "file"}, {Type::Float, "volume"}, {Type::Float, "pitch"}, {Type::Float, "pitchVariance"}}, [](Call& c) {
        const SoundId id = soundFile(c.GetString(0));
        if (id != kInvalidSound) AUDIO.play(id, c.GetFloat(1), variedPitch(c.GetFloat(2), c.GetFloat(3)), AUDIO.categoryOf(id));
    });
    // Audio.PlayAt(file, position, range, volume, pitch, pitchVariance): a one-shot heard from `position`, fading out over `range` metres
    ScriptAPI::BindStatic("Audio", "PlayAt", Type::Void, {{Type::String, "file"}, {Type::Vec3, "position"}, {Type::Float, "range"}, {Type::Float, "volume"}, {Type::Float, "pitch"}, {Type::Float, "pitchVariance"}}, [](Call& c) {
        const SoundId id = soundFile(c.GetString(0));
        if (id == kInvalidSound) return;
        const TDWorld::Vector3 p = tv(c.GetVec3(1));
        AUDIO.playAt3D(id, p.x, p.y, p.z, c.GetFloat(2), 1.5f, c.GetFloat(3), RolloffMode::INVERSE, AUDIO.categoryOf(id), variedPitch(c.GetFloat(4), c.GetFloat(5)));
    });
    ScriptAPI::BindStatic("Audio", "DuckMusic",   Type::Void, {{Type::Float, "amount"}, {Type::Float, "seconds"}}, [](Call& c) { Music::Duck(c.GetFloat(0), c.GetFloat(1)); });
    ScriptAPI::BindStatic("Audio", "UnduckMusic", Type::Void, {{Type::Float, "seconds"}}, [](Call& c) { Music::Unduck(c.GetFloat(0)); });

    // Prefs: small values that survive the app being killed (engine/Prefs.h)
    ScriptAPI::BindStatic("Prefs", "GetInt", Type::Int,  {{Type::String, "key"}, {Type::Int, "default"}}, [](Call& c) { c.ReturnInt(Prefs::getInt(c.GetString(0).c_str(), c.GetInt(1))); });
    ScriptAPI::BindStatic("Prefs", "SetInt", Type::Void, {{Type::String, "key"}, {Type::Int, "value"}}, [](Call& c) { Prefs::setInt(c.GetString(0).c_str(), c.GetInt(1)); });
    ScriptAPI::BindStatic("Random", "Value", Type::Float, {}, [](Call& c) { c.ReturnFloat((float)(rand() % 100001) / 100000.f); });
    ScriptAPI::BindStatic("Random", "Range", Type::Float, {{Type::Float, "min"}, {Type::Float, "max"}}, [](Call& c) {
        const float lo = c.GetFloat(0), hi = c.GetFloat(1);
        c.ReturnFloat(lo + (hi - lo) * ((float)(rand() % 100001) / 100000.f));
    });

    // Animation by state key (assets/Rigs/<n>.toml [states]; else a clip with that name). Which states exist and when
    // they play is script code (AnimStates.gs, Enemy.gs).
    auto animOf = [](Call& c) -> Anim3D::Animator* { Node3D* n = c.GetNode(0); return n ? animatorOf(n) : nullptr; };
    ScriptAPI::BindStatic("Anim", "Play", Type::Void, {{Type::Node, "node"}, {Type::String, "state"}, {Type::Float, "fade"}}, [animOf](Call& c) {
        if (Anim3D::Animator* an = animOf(c)) AnimStates::play(an, c.GetString(1).c_str(), c.GetFloat(2));
    });
    ScriptAPI::BindStatic("Anim", "PlayOnce", Type::Void, {{Type::Node, "node"}, {Type::String, "state"}, {Type::Float, "fade"}}, [animOf](Call& c) {
        if (Anim3D::Animator* an = animOf(c)) AnimStates::play(an, c.GetString(1).c_str(), c.GetFloat(2));   // the clip's own loop flag decides
    });
    ScriptAPI::BindStatic("Anim", "SetState", Type::Bool, {{Type::Node, "node"}, {Type::String, "state"}, {Type::Float, "fade"}}, [animOf](Call& c) {
        Anim3D::Animator* an = animOf(c);
        c.ReturnBool(an && AnimStates::setState(an, c.GetString(1).c_str(), c.GetFloat(2)));   // plays only when the state changed
    });
    ScriptAPI::BindStatic("Anim", "HasLayer", Type::Bool, {{Type::Node, "node"}, {Type::String, "state"}}, [animOf](Call& c) {
        Anim3D::Animator* an = animOf(c);
        c.ReturnBool(an && AnimStates::layerOf(an, c.GetString(1).c_str(), nullptr) >= 0);
    });
    ScriptAPI::BindStatic("Anim", "PlayLayer", Type::Bool, {{Type::Node, "node"}, {Type::String, "state"}, {Type::Float, "fade"}}, [animOf](Call& c) {
        Anim3D::Animator* an = animOf(c);
        c.ReturnBool(an && AnimStates::playLayer(an, c.GetString(1).c_str(), c.GetFloat(2)));
    });
    ScriptAPI::BindStatic("Anim", "StopLayers", Type::Void, {{Type::Node, "node"}, {Type::Float, "fade"}}, [animOf](Call& c) {
        AnimStates::stopLayers(animOf(c), c.GetFloat(1));
    });
    ScriptAPI::BindStatic("Anim", "SetSpeed", Type::Void, {{Type::Node, "node"}, {Type::Float, "speed"}}, [animOf](Call& c) {
        if (Anim3D::Animator* an = animOf(c)) Anim3D::setAnimSpeed(an, c.GetFloat(1));
    });

    // ── Audio / camera feedback ───────────────────────────────────────────────
    ScriptAPI::BindStatic("Audio", "UpdateListener", Type::Void, {}, [](Call&) { Cam::UpdateAudioListener(); });
    // Audio.StartLoop(file, volume): loops `file` as music until StopLoop(file); a no-op while it already loops
    ScriptAPI::BindStatic("Audio", "StartLoop", Type::Bool, {{Type::String, "file"}, {Type::Float, "volume"}}, [](Call& c) {
        const std::string file = c.GetString(0);
        const SoundId id = soundFile(file, AudioCategory::MUSIC, true);
        if (id == kInvalidSound) { c.ReturnBool(false); return; }
        auto& loops = loopChannels();
        auto it = loops.find(file);
        if (it != loops.end()) {
            const ChannelState st = AUDIO.getChannelState(it->second);
            if (st.active && st.looping && st.soundId == id) { c.ReturnBool(true); return; }   // still playing (the channel may have been reused: checked)
        }
        const int ch = AUDIO.loop(id, c.GetFloat(1), 1.f, AudioCategory::MUSIC);
        loops[file] = ch;
        c.ReturnBool(ch >= 0);
    });
    ScriptAPI::BindStatic("Audio", "StopLoop", Type::Void, {{Type::String, "file"}}, [](Call& c) {
        auto& loops = loopChannels();
        auto it = loops.find(c.GetString(0));
        if (it == loops.end()) return;
        const SoundId id = soundFile(c.GetString(0), AudioCategory::MUSIC, true);
        const ChannelState st = AUDIO.getChannelState(it->second);
        if (st.active && st.soundId == id) AUDIO.stopChannel(it->second);
        loops.erase(it);
    });
    ScriptAPI::BindStatic("Audio", "StopMusic", Type::Void, {{Type::Float, "fade"}}, [](Call& c) { Music::Stop(c.GetFloat(0)); });
    // (screen shake is Camera3D.Shake(amount, seconds), see ScriptBindings.cpp)

}

} // namespace

namespace ScriptBindings {

void RegisterPlayerAPI() { registerAll(); }


} // namespace ScriptBindings
