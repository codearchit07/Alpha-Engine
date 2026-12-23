package AlphaGame;

import AlphaEngine;

// =============================================================================
// Camera.gs - the complete third-person camera rig.
//
// Attached by the scene file: a <Script alpha:src="res://scripts/Camera.gsrc"/> on the node.
//
// HOW IT STAYS FIXED
//   The Camera3D node is a CHILD of the player. Its transform.Position is LOCAL to the player: an offset, not a world
//   spot. The renderer places the eye at (player's interpolated position + that offset), so the camera is carried by
//   the player and can neither drift nor snap behind it. Nothing is chased in world space any more.
//   Node.InheritRotation = false: the camera follows the player's POSITION but does not turn with the player's body;
//   it looks where yaw / pitch say (the look drag), which is what the player aims with.
//
// THE OFFSET (what LateUpdate computes every frame, in the camera's own yaw/pitch frame)
//     offset = right * rightOffset + up * heightOffset - forward * backOffset
//   rightOffset / heightOffset / backOffset are this script's fields. They are eased with Vector3.Lerp when ADS or the
//   spring arm change them; the ORBIT itself is never lerped, so turning the view has no lag.
//
// INPUT
//   Input.Axis("Horizontal") / Input.Axis("Vertical") = the look drag in pixels since last frame. This script turns it
//   into yaw / pitch with its own sensitivity (normal / ADS / fire-drag). No native code rotates the camera.
//
// The engine camera (GetComponent<Camera3D>()) has only Yaw, Pitch, Fov (+ RotateBy / Shake). Where it is = this node.
// =============================================================================
public class Camera : NodeScript {
    private Camera3D camera;      // the engine camera (this script sits on the same node)
    Node3D player;
    private Button scopeBtn;              // btn-scope: its On state = scoped (ADS)
    private Joystick fireStick;           // fireJoy: held = firing (drag aims slower)

    // ── tuning (the old game config block / <Param> elements of the scene <Script> override these) ──
    // Field of view is given as the HORIZONTAL angle (degrees) and converted to the vertical one the renderer wants with the
    // screen's real aspect ratio (Camera3D.Aspect). So the player sees the same width of world on a 16:9 phone, a 20:9 phone
    // and a tablet, instead of the vertical angle stretching the picture on long screens.
    private float fovHorizontal = 90.0;    // hip-fire, degrees
    private float fovMinVertical = 35.0;   // degrees: the vertical angle never goes narrower ...
    private float fovMaxVertical = 80.0;   // ... or wider than this (ultra-wide / square screens)
    private float rightOffset = 0.22;      // shoulder, to the right of the player
    private float rightOffsetADS = 0.0;
    private float heightOffset = 1.76;     // above the player's feet
    private float backOffset = 1.38;       // behind the shoulder
    private float backOffsetADS = 0.05;
    private float adsForwardPush = 0.3;    // ADS leans the eye this far forward
    private float adsSpeed = 0.35;
    private SensitivityData sens = null;   // the look sensitivity (assets/Sensitivity/Default.toml)
    // (the scoped look and the zoom come from the equipped scope: Weapon.CurrentScope(), Scopes/<name>.toml)

    // Spring arm: pulling IN (something between shoulder and eye) is fast so the camera never pokes through geometry,
    // pushing back OUT once clear is slow so it does not pop the instant a wall is left behind.
    private float retractSpeed = 0.65;
    private float extendSpeed = 0.12;
    private float springStep = 0.18;    // max ray-march step of the spring arm (a probe is a sphere of eyeRadius, so steps up to that leave no gap)
    private float eyeRadius = 0.20;     // how close the eye may get to a surface (CameraData.Clearance)
    private float minDistance = 0.0;    // the arm never reaches in closer than this (CameraData.MinDistance)
    [Export("camera.maxPitch")] private float maxPitch = 1.2;
    [Export("camera.minPitch")] private float minPitch = -1.2;

    // ── state ────────────────────────────────────────────────────────────────
    private Node3D focus = null;                   // what the camera follows: the player, or (once eliminated) a living enemy
    private bool spectating = false;
    private bool attached = false;      // the node is parented to the player
    Vector3 rig = Vector3{0.22, 1.76, 1.38};   // current offset: X = right, Y = height, Z = back (eased toward the target)
    private float currentHFov = 1.57;   // the horizontal angle in use (radians, eased toward the target)
    private float armLen = 0.0;         // the arm's actual reach (eased toward the clear length)
    private bool armReady = false;
    private float sideOff = 0.0;        // the shoulder offset actually in use (pulled toward 0 near walls)
    private bool sideReady = false;
    private float frameDt = 0.016;      // this frame's time: every easing below is per second, not per frame, so it looks the same at any frame rate
    // ── look smoothing: the drag is taken into the aim over a few frames (a low-pass), so touch jitter and uneven frame times never show ──
    [Export("camera.lookSmoothing")] private float lookSmoothRate = 30.0;   // 1/s: the share of the pending drag taken per second (higher = tighter)
    private float lookPendYaw = 0.0;        // dragged, not yet turned into the aim (radians)
    private float lookPendPitch = 0.0;
    // ── recoil: each shot kicks the aim ONCE, at the moment the bullet leaves, and the kick STAYS: the aim does not come back. The kick of
    //    a shot (Weapon.gs: TakeCameraRecoilPitch / Yaw / Roll) is turned into the camera over a few hundredths of a second (so it is a quick jerk, not
    //    a pop), the whole of it, and nothing pulls the aim back afterwards - the player brings it back down by dragging. ──
    private float kickPendPitch = 0.0;     // kicked, not yet turned into the aim (radians, + = up)
    private float kickPendYaw = 0.0;
    private float rollKick = 0.0;          // the view's twist (radians): +impulse per bullet, springs back at rollRecover
    [Export("camera.rollRecover")] private float rollRecover = 14.0;   // 1/s: the twist halves every 1/rollRecover s (~50 ms)
    [Export("camera.kickRate")] private float kickRate = 40.0;   // 1/s: the share of the pending kick turned per second (40 = half of it in 17 ms)

    private bool Ads { get { return scopeBtn != null && scopeBtn.On; } }
    private bool Firing { get { return fireStick != null && fireStick.Held(); } }


    // the Weapon script lives on the Weapon node (the capsule in the player's hand)
    private Weapon weaponScript = null;
    private Weapon W() {
        if (weaponScript == null) {
            Node3D n = Scene.Find("PlayerWeapon");
            if (n != null) { weaponScript = n.GetComponent<Weapon>(); }
        }
        return weaponScript;
    }

    // The tunables are CameraData (Cameras/Default.toml), not engine data.
    private void ApplyData(CameraData d) {
        if (d == null) { return; }
        fovHorizontal = d.FovHorizontal;
        fovMinVertical = d.FovMinVertical;
        fovMaxVertical = d.FovMaxVertical;
        rightOffset = d.RightOffset;
        rightOffsetADS = d.RightOffsetADS;
        heightOffset = d.EyeHeight;
        backOffset = d.Distance;
        backOffsetADS = d.DistanceADS;
        adsForwardPush = d.AdsForwardPush;
        adsSpeed = d.AdsSpeed;
        retractSpeed = d.SpringArmRetractSpeed;
        extendSpeed = d.SpringArmExtendSpeed;
        minDistance = d.MinDistance;
        eyeRadius = d.Clearance;
    }

    public void Awake() {
        ApplyData(Assets.LoadDataObject<CameraData>("Default"));
        sens = Assets.LoadDataObject<SensitivityData>("Default");
        if (sens == null) { Debug.Warn("Camera: no assets/Sensitivity/Default.toml: the look uses a built-in sensitivity"); }
        camera = GetComponent<Camera3D>();
        // CameraData (Cameras/Default.toml) is the camera's tuning: it is pushed INTO the camera, over the scene element's alpha: values. (This
        // script reads camera.EyeHeight / camera.Distance live every frame - the debug panel sliders write them - so the data has to land there.)
        camera.RightOffset = rightOffset;
        camera.EyeHeight = heightOffset;
        camera.Distance = backOffset;
        scopeBtn = GetComponent<Button>("btn-scope");
        fireStick = GetComponent<Joystick>("fireJoy");
    }

    public void Start() {
        currentHFov = Math.ToRadians(fovHorizontal);
        camera.Fov = VerticalFov(currentHFov);
        Session.Fov = camera.Fov;
        if (camera.Pitch == 0.0) { camera.Pitch = 0.32; }
        rig = Vector3{rightOffset, heightOffset, backOffset};
    }

    // The player may not exist yet at Awake: parent the camera to it as soon as it does.
    private void Attach() {
        if (attached || !Scene.HasPlayer()) { return; }
        player = Scene.Player();
        if (player == null) { return; }
        Node.SetParent(player);
        Node.InheritRotation = false;     // follow the player's position, keep our own look direction
        focus = player;
        camera.Yaw = 3.14159265 - Math.ToRadians(player.Transform.Rotation.Y);   // start looking the way the player spawned facing (heading H = pi - yaw)
        attached = true;
        armReady = false;
        sideReady = false;
        rig = Vector3{rightOffset, heightOffset, backOffset};
    }

    // ── spectating: eliminated, the camera follows a living enemy until the player is back ──
    private Vector3 FocusPosition() {
        if (focus != null && focus != player) { return focus.WorldPosition; }
        return Scene.PlayerPosition();
    }

    private bool PlayerDown() {
        if (player == null) { return false; }
        Character3D pc = player.GetComponent<Character3D>();
        return pc != null && pc.Health <= 0;
    }

    private void Follow(Node3D target) {
        focus = target;
        Node.SetParent(target);
        Node.InheritRotation = false;
        armReady = false;
        sideReady = false;
    }

    private void TickSpectate() {
        if (!PlayerDown()) {
            if (spectating) {                         // the player is back (respawn): follow it again
                spectating = false;
                Follow(player);
            }
            return;
        }
        spectating = true;
        if (focus != null && focus != player) {       // the watched enemy died: pick the next one
            Character3D fc = focus.GetComponent<Character3D>();
            if (fc == null || fc.Health <= 0 || !focus.Active) { focus = null; }
        }
        if (focus != null && focus != player) { return; }
        Vector3 from = Scene.PlayerPosition();
        float best = 1000000.0;
        Node3D pick = null;
        for (Node3D e in Roles.Enemies()) {           // the nearest living enemy
            if (e == null || !e.Active) { continue; }
            Character3D ch = e.GetComponent<Character3D>();
            if (ch == null || ch.Health <= 0) { continue; }
            Vector3 d = e.WorldPosition - from;
            float dist = d.X * d.X + d.Z * d.Z;
            if (dist < best) { best = dist; pick = e; }
        }
        if (pick != null) { Follow(pick); }
    }

    // ── per frame: look, ADS, offset, FOV, shake ─────────────────────────────
    public void LateUpdate(float dt) {
        float dx = Input.Axis("Horizontal");
        float dy = Input.Axis("Vertical");

        if (!Scene.HasPlayer()) { return; }
        Attach();
        if (!attached) { return; }

        frameDt = dt;
        TickSpectate();
        Look(dx, dy);
        TickKick(dt);
        TickAds();
        Place();
        TickFov(dt);
        Audio.UpdateListener();          // 3D audio listener follows the final camera
    }

    // the look drag -> yaw / pitch (pitch is clamped by the engine to the engine data min / max). The drag goes into a pending amount and
    // a frame-rate independent share of it is turned each frame: an exponential low-pass of the input.
    private void Look(float dx, float dy) {
        float kx = 0.0032;                                        // used only when Sensitivity/Default.toml is missing
        float ky = 0.0032;
        Weapon w = W();
        if (sens != null) {
            kx = sens.HipFireHorizontal;
            ky = sens.HipFireVertical;
            if (Ads) {                                            // scoped: the equipped scope's row (2X / 4X / 8X), else the iron sights
                string label = "";
                ScopeData sc = null;
                if (w != null) { sc = w.CurrentScope(); }
                if (sc != null) { label = sc.Label; }
                kx = sens.Horizontal(label);
                ky = sens.Vertical(label);
            } else if (Firing) {                                  // dragging while firing: fine aim
                kx = kx * sens.FireDragScale;
                ky = ky * sens.FireDragScale;
                if (w != null) { kx = kx * w.AimScale(); ky = ky * w.AimScale(); }
            }
        }
        kx = kx * Session.AimSlow;                                // aim slowdown: less sensitive near a target (AimAssist.gs)
        ky = ky * Session.AimSlow;
        lookPendYaw += dx * kx;
        lookPendPitch += dy * ky;
        // aim friction: near a target the pending drag is used up faster, so the camera stops sooner instead of gliding on
        float take = 1.0 - Math.Pow(0.5, frameDt * lookSmoothRate * (1.0 + Session.AimFriction * 2.0));
        float stepYaw = lookPendYaw * take;
        float stepPitch = lookPendPitch * take;
        lookPendYaw -= stepYaw;
        lookPendPitch -= stepPitch;
        Session.LookYawRate = stepYaw / Math.Max(frameDt, 0.0001);                                           // the weapon sway lags behind the turn
        Session.LookPitchRate = stepPitch / Math.Max(frameDt, 0.0001);
        camera.RotateBy(stepYaw, stepPitch);
    }

    // ADS: ease the target offset, hide the player's mesh while scoped
    private void TickAds() {
        bool ads = Ads;
        heightOffset = camera.EyeHeight;                                 // <Camera3D alpha:eyeHeight / alpha:distance>; the debug panel sliders write these live
        float liveBack = camera.Distance;
        if (liveBack <= 0.0) { liveBack = backOffset; }

        Vector3 target = Vector3{rightOffset, heightOffset, liveBack};
        if (ads) { target = Vector3{rightOffsetADS, heightOffset, backOffsetADS - adsForwardPush}; }

        rig = Vector3.Lerp(rig, target, Ease(adsSpeed));
    }

    // a per-frame easing factor written for 60 fps, made frame-rate independent: the same fraction of the gap closes per second at any fps
    private float Ease(float perFrameAt60) {
        return 1.0 - Math.Pow(1.0 - Math.Clamp(perFrameAt60, 0.0, 0.999), frameDt * 60.0);
    }

    // ── CAMERA RECOIL (the weapon model's own recoil and sway are WeaponMotion.gs) ──
    // Weapon.gs collects the kick of every shot fired (CameraRecoil*Deg of the weapon's toml). It goes into the pending kick here and
    // is turned into the camera at kickRate: the full amount, once, never recovered. (Looking up = a smaller camera.Pitch.)
    private void TickKick(float dt) {
        Weapon w = W();
        if (w != null) {
            kickPendPitch += w.TakeCameraRecoilPitch();
            kickPendYaw += w.TakeCameraRecoilYaw();
            rollKick += w.TakeCameraRecoilRoll();
        }
        if (rollKick != 0.0) {                                    // the twist of the bullets just fired: a quick jerk, then back to level
            rollKick *= Math.Pow(0.5, dt * rollRecover);
            if (Math.Abs(rollKick) < 0.00005) { rollKick = 0.0; }
            camera.Roll = rollKick;
        }
        if (kickPendPitch == 0.0 && kickPendYaw == 0.0) { return; }
        float take = 1.0 - Math.Pow(0.5, dt * kickRate);
        float stepPitch = kickPendPitch * take;
        float stepYaw = kickPendYaw * take;
        if (Math.Abs(kickPendPitch) < 0.00005) { stepPitch = kickPendPitch; }     // the tail of the exponential: finish it
        if (Math.Abs(kickPendYaw) < 0.00005) { stepYaw = kickPendYaw; }
        kickPendPitch -= stepPitch;
        kickPendYaw -= stepYaw;
        camera.Pitch = Math.Clamp(camera.Pitch - stepPitch, minPitch, maxPitch);
        camera.Yaw = camera.Yaw + stepYaw;
    }

    // desiredPosition = player + right * rightOffset + up * heightOffset - forward * backOffset, stored LOCAL to the player
    private void Place() {
        float yaw = camera.Yaw;
        float pitch = camera.Pitch;
        float cp = Math.Cos(pitch);
        Vector3 right = Vector3{Math.Cos(yaw), 0.0, Math.Sin(yaw)};
        Vector3 forward = Vector3{Math.Sin(yaw) * cp, -Math.Sin(pitch), -Math.Cos(yaw) * cp};

        // clip against geometry using the player's PHYSICS position (world); the result is a delta from the player
        Vector3 p = FocusPosition();
        float side = ClipSide(p, right, rig.X);
        Vector3 shoulder = p + right * side + Vector3.Up * rig.Y;

        Vector3 eye = shoulder;
        if (rig.Z > 0.01) {
            eye = ClipArm(shoulder, forward * -1.0, rig.Z);
        } else {
            armReady = false;                          // leaning forward of the shoulder (ADS): nothing behind to clip
            eye = shoulder + forward * (-rig.Z);
        }
        transform.Position = eye - p;                  // LOCAL to the player (the node does not inherit its rotation)
    }

    // horizontal angle -> the vertical angle for this screen's shape, kept inside the allowed range
    private float VerticalFov(float horizontal) {
        float aspect = camera.Aspect;
        if (aspect < 0.5) { aspect = 1.78; }
        float v = 2.0 * Math.Atan(Math.Tan(horizontal * 0.5) / aspect);
        // The minimum narrows with the zoom, or a strong AdsZoom (8x) would stop at fovMinVertical and never zoom in further.
        float zoom = Math.Tan(Math.ToRadians(fovHorizontal) * 0.5) / Math.Tan(horizontal * 0.5);
        if (zoom < 1.0) { zoom = 1.0; }
        float minV = Math.Max(Math.ToRadians(fovMinVertical) / zoom, Math.ToRadians(1.0));
        return Math.Clamp(v, minV, Math.ToRadians(fovMaxVertical));
    }

    private void TickFov(float dt) {
        float hip = Math.ToRadians(fovHorizontal);
        float target = hip;
        if (Ads) {                                                                   // the equipped scope's zoom narrows the view
            float zoom = 1.0;
            Weapon w = W();
            ScopeData sc = null;
            if (w != null) { sc = w.CurrentScope(); }
            if (sc != null) { zoom = Math.Max(sc.Zoom, 1.0); }
            target = 2.0 * Math.Atan(Math.Tan(hip * 0.5) / zoom);
        }
        currentHFov += (target - currentHFov) * Math.Min(8.0 * dt, 1.0);
        camera.Fov = VerticalFov(currentHFov);
    }

    // ── spring arm: ray-march from the shoulder out to the eye, pull in short of geometry ──
    // The march finds the first blocked sample, then a few halvings between the last clear one and it place the reach to a few millimetres: the
    // length follows the geometry smoothly instead of jumping a whole step at a time. The resulting length is EASED (fast in, slow out).
    Vector3 ClipArm(Vector3 from, Vector3 dir, float len) {
        float step = Math.Clamp(len * 0.06, 0.1, springStep);
        float safeLen = len;
        float clear = 0.0;
        float t = eyeRadius;
        while (t < len) {
            if (Physics.SphereClip(from + dir * t, eyeRadius)) {
                float lo = clear;
                float hi = t;
                for (int i = 0; i < 5; i++) {
                    float mid = (lo + hi) * 0.5;
                    if (Physics.SphereClip(from + dir * mid, eyeRadius)) { hi = mid; } else { lo = mid; }
                }
                safeLen = Math.Max(lo, Math.Min(minDistance, len));
                break;
            }
            clear = t;
            t += step;
        }

        if (!armReady) {
            armLen = safeLen;
            armReady = true;
        } else {
            float sudden = 0.0;
            if (armLen > 0.01) { sudden = Math.Clamp((armLen - safeLen) / armLen, 0.0, 1.0); }
            float sp = extendSpeed;
            if (safeLen < armLen) { sp = Math.Clamp(retractSpeed + sudden * 0.15, 0.0, 1.0); }
            armLen += (safeLen - armLen) * Ease(sp);
            // the eased pull-in may lag behind a wall that appears suddenly, but never so far that the eye ends up closer to the surface
            // than a sixth of the clearance: a smooth glide in, with no snap AND no seeing through the wall
            if (armLen > safeLen + eyeRadius * 0.85) { armLen = safeLen + eyeRadius * 0.85; }
        }
        return from + dir * armLen;
    }

    // Sideways counterpart: ray-march from the player's centre toward the shoulder and pull the offset toward 0
    // if that side is blocked (never past it to the other shoulder). Refined and eased exactly like the arm.
    private float ClipSide(Vector3 center, Vector3 right, float desired) {
        if (desired <= 0.001) { sideOff = 0.0; sideReady = true; return 0.0; }

        Vector3 origin = center + Vector3.Up * rig.Y;
        float step = Math.Clamp(desired * 0.15, 0.08, springStep);
        float safe = desired;
        float clear = 0.0;
        float t = eyeRadius;
        while (t < desired) {
            if (Physics.SphereClip(origin + right * t, eyeRadius)) {
                float lo = clear;
                float hi = t;
                for (int i = 0; i < 5; i++) {
                    float mid = (lo + hi) * 0.5;
                    if (Physics.SphereClip(origin + right * mid, eyeRadius)) { hi = mid; } else { lo = mid; }
                }
                safe = lo;
                break;
            }
            clear = t;
            t += step;
        }

        if (!sideReady) {
            sideOff = safe;
            sideReady = true;
        } else {
            float sudden = 0.0;
            if (sideOff > 0.01) { sudden = Math.Clamp((sideOff - safe) / sideOff, 0.0, 1.0); }
            float sp = extendSpeed;
            if (safe < sideOff) { sp = Math.Clamp(retractSpeed + sudden * 0.15, 0.0, 1.0); }
            sideOff += (safe - sideOff) * Ease(sp);
            if (sideOff > safe + eyeRadius * 0.85) { sideOff = safe + eyeRadius * 0.85; }
        }
        return Math.Clamp(sideOff, 0.0, desired);
    }
}
