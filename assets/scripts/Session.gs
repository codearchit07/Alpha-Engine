package AlphaGame;

import AlphaEngine;

// =============================================================================
// Session.gs — a HELPER script: plain class, does NOT inherit NodeScript, never attached to a node.
// Holds the shared state several scripts need: the game phase (the GameState enum), the HUD's input flags, the kill count,
// the lobby stage spot and the debug toggles. It is compiled with all the other scripts (assets/scripts/*.gs); use it anywhere:
//     Session.Sprinting = true;      if (Session.State == GameState.Match) { ... }
// Fields are static, so there is one copy for the whole game.
// =============================================================================
public class Session {
    public static GameState State = GameState.Lobby;   // the game phase (GameState.gs)

    public static bool Sprinting = false;   // the sprint toggle (Hud.gs)
    public static bool Aiming = false;      // scope / ADS on (Hud.gs)
    public static bool PlayerAlive = true;  // false while the local player is eliminated (PlayerMover.gs)
    public static bool Firing = false;      // fire stick held (Hud.gs)
    public static float MoveRate = 0.0;     // 0..1: how hard the player moves - the stick's push, a sprint counts as full (Hud.gs); widens the bullet spread (Weapon.gs)
    public static float AimSlow = 1.0;      // look-sensitivity multiplier near a target (AimAssist.gs -> Camera.Look): 1 = normal
    public static float AimFriction = 0.0;  // 0..1: how much the look drag is damped near a target (AimAssist.gs -> Camera.Look)
    public static float LookYawRate = 0.0;   // how fast the camera is being turned (rad/s, Camera.gs): the weapon sway lags behind it (WeaponMotion.gs)
    public static float LookPitchRate = 0.0;
    public static bool SceneReady = false;  // the scene that was loaded has finished setting itself up (MatchSpawner / LobbyScreen set it); Loading.gs keeps the loading screen until then
    public static bool Airborne = false;    // the player is off the floor (PlayerMover.gs); widens the bullet spread (Weapon.gs)
    public static float Fov = 1.0;          // the camera's vertical field of view in radians (Camera.gs); Hud.gs sizes the crosshair with it
    public static int Kills = 0;

    // The lobby stage: where the party's 3D characters stand in the Lobby scene (Levels/Lobby.xml). A static field of a struct type.
    public static Vector3 Stage = Vector3{};
    public static float StageCamDist = 4.2;   // camera distance in front of the line of characters

    // debug toggles (DebugActions.gs owns the switches; PlayerMover.gs / Weapon.gs read these)
    public static bool GodMode = false;     // the player takes no damage
    public static bool NoRecoil = false;    // Weapon.Spread() adds no spread
    public static bool AimAssist = true;    // master aim-assist switch (a weapon can still turn it off for itself)

    public static void Reset() {
        Sprinting = false;
        Aiming = false;
        Firing = false;
        PlayerAlive = true;
        MoveRate = 0.0;
        Airborne = false;
        LookYawRate = 0.0;
        LookPitchRate = 0.0;
        AimSlow = 1.0;
        AimFriction = 0.0;
        Kills = 0;
    }
}
