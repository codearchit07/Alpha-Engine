package AlphaGame;

import AlphaEngine;
import lang;

// =============================================================================
// AnimStates.gs — which animation state a character plays, from how it moves and whether it fires / aims.
// A HELPER script (plain class; compiled with the other scripts, never attached). PlayerMover.gs calls AnimStates.Locomotion() every frame;
// LobbyStage.gs uses it for the lobby characters.
// The states are the AnimState enum; AnimStates.Name() gives the KEY the rig knows it by (animation.json rigs.<n>.states).
// The engine only provides Anim.SetState / PlayLayer / StopLayers / SetSpeed; every threshold below is yours.
// =============================================================================
public enum AnimState {
    Idle,
    Walk,
    StrafeLeft,   // moving sideways (the body faces the camera): the stick is 50..130 degrees off the camera
    StrafeRight,
    WalkBack,     // moving away from the camera
    Sprint,
    Fall,
    Shoot,        // fire (whole-body clip, or the overlay layer when the rig has one)
    ShootWalk,    // fire while moving
    AimIdle,      // scoped
    AimWalk       // scoped, moving
}

public class AnimStates {
    public static float SprintAbove = 4.0;     // m/s: faster than this = Sprint
    public static float StrafeFrom = 45.0;     // degrees off the camera heading: from here the move is a strafe ...
    public static float BackFrom = 130.0;      // ... and from here it is a walk backwards
    public static float WalkAbove = 0.3;       // m/s: faster than this = Walk (and the *Walk variants)
    public static float FadeFast = 0.12;       // blend into Shoot / Fall
    public static float FadeNormal = 0.22;     // every other blend: long enough that Idle <-> Walk <-> Sprint never pops
    public static float LayerFade = 0.14;
    public static float SpeedSmoothing = 0.2;  // share of the gap to the wanted playback speed closed per call (the clip speeds up / slows down smoothly)
    private static Dictionary<string, int> lastLoco = new Dictionary<string, int>();       // per character: 0 idle, 1 walk, 2 sprint (the hysteresis memory)
    private static Dictionary<string, float> playSpeed = new Dictionary<string, float>();  // per character: the playback speed now

    // the animation.json state key of an AnimState
    public static string Name(AnimState s) {
        if (s == AnimState.Walk) { return "Walk"; }
        if (s == AnimState.StrafeLeft) { return "StrafeLeft"; }
        if (s == AnimState.StrafeRight) { return "StrafeRight"; }
        if (s == AnimState.WalkBack) { return "WalkBack"; }
        if (s == AnimState.Sprint) { return "Sprint"; }
        if (s == AnimState.Fall) { return "Fall"; }
        if (s == AnimState.Shoot) { return "Shoot"; }
        if (s == AnimState.ShootWalk) { return "ShootWalk"; }
        if (s == AnimState.AimIdle) { return "AimIdle"; }
        if (s == AnimState.AimWalk) { return "AimWalk"; }
        return "Idle";
    }

    // pure locomotion from speed + ground contact (never includes firing / aiming)
    public static AnimState LocomotionState(float speed, bool grounded) {
        if (!grounded) { return AnimState.Fall; }
        if (speed > SprintAbove) { return AnimState.Sprint; }
        if (speed > WalkAbove) { return AnimState.Walk; }
        return AnimState.Idle;
    }

    // Like LocomotionState, but a character that is already walking / sprinting keeps that state until the speed drops clearly below the
    // threshold that started it, so a speed hovering around a threshold does not flicker between two clips.
    public static AnimState StableLocomotion(string key, float speed, bool grounded) {
        int prev = lastLoco.GetOrDefault(key, 0);
        int next = 0;
        if (speed > SprintAbove || (prev == 2 && speed > SprintAbove - 0.7)) { next = 2; }
        else if (speed > WalkAbove || (prev >= 1 && speed > WalkAbove * 0.5)) { next = 1; }
        lastLoco.Put(key, next);
        if (!grounded) { return AnimState.Fall; }
        if (next == 2) { return AnimState.Sprint; }
        if (next == 1) { return AnimState.Walk; }
        return AnimState.Idle;
    }

    // `rel` = the heading of the movement relative to where the body faces (the camera), degrees: 0 forward, + left, - right, 180 back.
    // The body always faces the camera, so a sideways or backwards move is a strafe / back-walk state, not a turn.
    public static AnimState Directional(AnimState loco, float rel) {
        if (loco != AnimState.Walk) { return loco; }
        float a = Math.Abs(rel);
        if (a >= BackFrom) { return AnimState.WalkBack; }
        if (a >= StrafeFrom) { if (rel > 0.0) { return AnimState.StrafeLeft; } return AnimState.StrafeRight; }
        return loco;
    }

    public static void Locomotion(Node3D n, float speed, bool grounded, bool firing, bool scoped, float rel) {
        AnimState loco = Directional(StableLocomotion(n.Name, speed, grounded), rel);

        // firing / aiming overlay: if the rig plays it on its own layer, locomotion keeps running underneath
        AnimState fireState = AnimState.Shoot;
        if (scoped) { fireState = AnimState.AimIdle; }
        AnimState target = loco;
        if (firing && Anim.HasLayer(n, Name(fireState))) {
            float fade = FadeNormal;
            if (loco == AnimState.Fall) { fade = FadeFast; }
            Anim.SetState(n, Name(loco), fade);
            Anim.PlayLayer(n, Name(fireState), LayerFade);
        } else {
            // whole-body clips: one clip covers movement + firing together
            Anim.StopLayers(n, FadeNormal);
            if (!grounded) { target = AnimState.Fall; }
            else if (firing && scoped) { if (loco != AnimState.Idle) { target = AnimState.AimWalk; } else { target = AnimState.AimIdle; } }
            else if (firing) { if (loco != AnimState.Idle) { target = AnimState.ShootWalk; } else { target = AnimState.Shoot; } }
            float fade = FadeNormal;
            if (target == AnimState.Shoot || target == AnimState.Fall) { fade = FadeFast; }
            Anim.SetState(n, Name(target), fade);
        }

        // scale walk / run animation speed with movement speed (eased, so the clip never jumps to a new speed)
        float wanted = 1.0;
        if (target == AnimState.Walk || target == AnimState.ShootWalk || target == AnimState.StrafeLeft || target == AnimState.StrafeRight || target == AnimState.WalkBack) { wanted = 0.5 + speed * 0.18; }
        else if (target == AnimState.Sprint) { wanted = 0.6 + speed * 0.12; }
        float cur = playSpeed.GetOrDefault(n.Name, 1.0);
        cur = cur + (wanted - cur) * SpeedSmoothing;
        playSpeed.Put(n.Name, cur);
        Anim.SetSpeed(n, cur);
    }
}
