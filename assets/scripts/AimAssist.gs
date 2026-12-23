package AlphaGame;

import AlphaEngine;

// =============================================================================
// AimAssist.gs — aim assist, entirely in script (there is no native aim-assist code any more).
//
// It helps ONLY while the crosshair is on or near an enemy: the view ray passes through its hit-box, or within aim.acquireRadius metres of ANY point of
// its height - the feet up to aim.headMargin above the head - so an aim above the head or beside the body still finds it. Four parts:
//   * TARGET ACQUISITION: one consistent target. The enemy the crosshair is closest to (in angle) wins; the one already locked gets a bias
//     (aim.lockBias) and is kept for aim.lockTime seconds, so two enemies side by side do not make the aim flip between them.
//   * MAGNETISM: with the target acquired the camera is always drawn a little toward its BODY (aim.magnetMax, only when the crosshair is close);
//     while the fire stick is held (or scoped) the pull is FORCEFUL: the angle to the body times the weapon's AimStrength times aim.pullBoost, up to aim.maxSpeed.
//   * SLOWDOWN: the nearer the crosshair is to the target the lower the look sensitivity (Session.AimSlow, read by Camera.Look): aim.slowMin at the centre.
//   * FRICTION: near the target the look drag stops sooner (Session.AimFriction, read by Camera.Look): the camera is less slippery.
// Both pulls fade with distance - full inside nearDist, gone at the weapon's AimRange (Weapons/<n>.toml) - and the player's own turn away cancels them.
// The tracking follows the target's own movement. Nothing is ever snapped.
// The hit-boxes are found by their physics layer (a cloned prefab renames its children, so a name is no use): head = layer 4, body = 2.
//
// Attached by the scene file: a <Script alpha:src="res://scripts/AimAssist.gsrc"/> on the node.
// =============================================================================
public class AimAssist : NodeScript {
    private Camera3D camera;
    private Camera rig;                   // the camera rig on this node: the assist reports its turns so the recoil does not pull the aim back past them
    private Joystick fireStick;
    private Button scopeBtn;              // btn-scope: its On state = scoped (ADS)

    [Export("aim.maxSpeed")]     private float maxSpeed = 3.2;         // the most the FORCEFUL pull turns the camera, rad/s (~180 deg/s)
    [Export("aim.minPull")]      private float minPull = 0.8;          // rad/s: the forceful pull never drops below this while the aim is off the point
    [Export("aim.pullBoost")]    private float pullBoost = 2.2;         // x the weapon's AimStrength: how hard the forceful pull is
    [Export("aim.rampTime")]     private float rampTime = 0.18;        // seconds: the forceful pull eases in over this after the fire stick goes down (no jerk as the first bullet leaves)
    [Export("aim.magnetMax")]    private float magnetMax = 0.45;       // rad/s: the most the gentle magnetism (fire stick NOT held) turns the camera
    [Export("aim.magnetGain")]   private float magnetGain = 1.2;        // 1/s: the gentle magnetism = the angle to the body times this
    [Export("aim.trackGain")]    private float trackPerStrength = 0.09;  // share of the target's own movement followed = AimStrength * this (capped at 1)
    [Export("aim.bodyHold")]     private float bodyHold = 1.3;         // a body the aim is already on stays locked until it is this many body radii off
    [Export("aim.deadAngle")]    private float deadAngle = 0.004;      // radians: this close to the point the pull stops
    [Export("aim.nearDist")]     private float nearDist = 6.0;         // metres: inside this the magnet is at full strength
    [Export("aim.acquireRadius")] private float acquireRadius = 1.6;   // metres: the view ray may pass this far from any point of the enemy (feet .. above the head) and still acquire it
    [Export("aim.maxConeDeg")]   private float maxConeDeg = 20.0;      // degrees: ... but never wider than this angle (up close 1.6 m would be a huge cone)
    [Export("aim.headMargin")]   private float headMargin = 0.9;       // metres above the head that still count as "near the enemy"
    [Export("aim.coneHold")]     private float coneHold = 1.4;         // a target the aim is already on is kept until it is this many times wider off
    [Export("aim.lockTime")]     private float lockTime = 0.45;        // seconds a newly acquired target is kept even if another one becomes closer to the crosshair
    [Export("aim.lockBias")]     private float lockBias = 0.55;        // the locked target's offset counts this much (<1 = preferred) against a challenger
    [Export("aim.slowMin")]      private float slowMin = 0.5;          // the look sensitivity on the target's centre (1 = no slowdown)
    [Export("aim.friction")]     private float frictionMax = 1.0;      // 0..1: how much the look drag is damped on the target's centre
    [Export("aim.magnetProx")]   private float magnetProx = 0.5;       // 0..1: the gentle magnetism needs the crosshair at least this "on target" (1 = dead centre, 0 = the acquisition edge)
    [Export("aim.headHold")]     private float headHold = 1.25;        // an aim already on the head stays on it until it is this many head radii off
    [Export("aim.userFade")]     private float userFade = 0.6;         // rad/s of the player's own turn away from the target that cancels the pull
    [Export("aim.headLayer")]    private int headLayer = 4;            // physics layers of the hit-boxes (world/Layers.h)
    [Export("aim.bodyLayer")]    private int bodyLayer = 2;
    [Export("camera.maxPitch")]  private float maxPitch = 1.2;
    [Export("camera.minPitch")]  private float minPitch = -1.2;

    private Node3D lastTarget = null;
    private Node3D lockedNode = null;     // target acquisition: the enemy the assist is committed to ...
    private float triggerTime = 0.0;     // how long the fire stick / scope has been held
    private float lockTimer = 0.0;        // ... and for how much longer it is kept against a challenger
    private bool lastTargetHead = false;
    private Node3D lastTarget2 = null;    // the target the tracking is following (lastTarget is the hit-box lock; this one only exists while the assist is active)
    private bool lastBestHead = false;
    public bool TargetIsHead = false;     // which hit-box the assist is on right now

    private float assistYawVel = 0.0;     // the pull being applied (rad/s), eased
    private float assistPitchVel = 0.0;
    private float lastBestYaw = 0.0;      // where the locked target was last frame (direction from the eye): its change is the target's own movement
    private float lastBestPitch = 0.0;
    private bool haveBest = false;
    private float lastYaw = 0.0;          // the aim as this script left it last frame: what changed since is the player's own turn
    private float lastPitch = 0.0;
    private bool haveLast = false;
    private float userYawVel = 0.0;       // the player's own turn (rad/s), smoothed
    private float userPitchVel = 0.0;

    // the Weapon script lives on the Weapon node (the capsule in the player's hand)
    private Weapon weaponScript = null;
    private Weapon W() {
        if (weaponScript == null) {
            Node3D n = Scene.Find("PlayerWeapon");
            if (n != null) { weaponScript = n.GetComponent<Weapon>(); }
        }
        return weaponScript;
    }

    public void Awake() {
        camera = GetComponent<Camera3D>();
        rig = GetComponent<Camera>();
        fireStick = GetComponent<Joystick>("fireJoy");
        scopeBtn = GetComponent<Button>("btn-scope");
    }

    private float WrapAngle(float a) {
        while (a > Mathf.PI) { a -= Mathf.TwoPi; }
        while (a < -Mathf.PI) { a += Mathf.TwoPi; }
        return a;
    }

    // a per-second easing: the fraction of the gap closed in dt when the gap halves every 1/rate seconds
    private float Ease(float rate, float dt) {
        return 1.0 - Math.Pow(0.5, rate * dt);
    }

    // The distance between the view ray (origin o, unit direction f) and the point (px, py, pz); `along` = how far ahead of the eye its closest point is.
    private float RayDistance(Vector3 o, Vector3 f, float px, float py, float pz) {
        float vx = px - o.X;
        float vy = py - o.Y;
        float vz = pz - o.Z;
        float along = vx * f.X + vy * f.Y + vz * f.Z;
        if (along < 0.0) { return Math.Sqrt(vx * vx + vy * vy + vz * vz); }
        float qx = vx - f.X * along;
        float qy = vy - f.Y * along;
        float qz = vz - f.Z * along;
        return Math.Sqrt(qx * qx + qy * qy + qz * qz);
    }

    public void Update(float dt) {
        if (!Scene.HasPlayer()) {
            lastTarget = null;
            lockedNode = null;
            Session.AimSlow = 1.0;
            Session.AimFriction = 0.0;
            haveLast = false;
            return;
        }
        if (W() == null) { return; }
        // the assist exists only while the fire stick is held (hip fire and ADS alike): otherwise it is off and forgets its target, so the
        // next burst acquires a fresh one and nothing pulls the view while the player is only looking around
        if (!Session.Firing) {
            lastTarget = null;
            lockedNode = null;
            Session.AimSlow = 1.0;
            Session.AimFriction = 0.0;
            userYawVel = 0.0;
            userPitchVel = 0.0;
            haveLast = false;
            return;
        }

        float yaw = camera.Yaw;
        float pitch = camera.Pitch;

        // what the player turned since this script last left the aim (smoothed): the pull gives way to it
        if (haveLast && dt > 0.0001) {
            float k = Ease(20.0, dt);
            userYawVel += (WrapAngle(yaw - lastYaw) / dt - userYawVel) * k;
            userPitchVel += ((pitch - lastPitch) / dt - userPitchVel) * k;
        }

        // the view ray (the same convention as Camera.gs)
        Vector3 eye = camera.WorldPosition;
        float cp = Math.Cos(pitch);
        Vector3 f = Vector3{Math.Sin(yaw) * cp, -Math.Sin(pitch), -Math.Cos(yaw) * cp};

        Node3D best = null;
        bool bestHead = false;
        float bestDist = 0.0;
        float bestYaw = 0.0;
        float bestPitch = 0.0;
        float bestProx = 0.0;
        float bestScore = 1000000.0;
        float cullRange = Math.Max(W().AimRange(), nearDist) + 4.0;     // beyond the weapon's aim range the assist is gone anyway
        bool lkFound = false;             // the locked target's own numbers this frame (target acquisition)
        bool lkHead = false;
        float lkDist = 0.0;
        float lkYaw = 0.0;
        float lkPitch = 0.0;
        float lkProx = 0.0;

        for (Node3D e in Roles.Enemies()) {
            if (e == null) { continue; }
            // cheap rejects BEFORE the hit-box scan (child walk + bounds are many native calls): too far for the weapon, or far off the view ray
            Vector3 ep = e.WorldPosition;
            float qx = ep.X - eye.X;
            float qy = ep.Y - eye.Y;
            float qz = ep.Z - eye.Z;
            float ql = Math.Sqrt(qx * qx + qy * qy + qz * qz);
            if (ql > cullRange) { continue; }
            if (ql > 4.0 && qx * f.X + qy * f.Y + qz * f.Z < ql * 0.6) { continue; }   // more than ~53 degrees off the view ray: no point of it is near the crosshair
            Character3D ch = e.GetComponent<Character3D>();
            if (ch == null || ch.Health <= 0) { continue; }

            // the enemy's attackable hit-boxes, by physics layer: where a bullet really counts
            bool haveHead = false;
            bool haveBody = false;
            Vector3 headC = Vector3{};
            float headR = 0.0;
            Vector3 bodyC = Vector3{};
            float bodyR = 0.0;
            float bodyHalf = 0.0;
            int kids = e.ChildCount();
            for (int i = 0; i < kids; i++) {
                Node3D kid = e.Child(i);
                if (kid == null) { continue; }
                Collision3D box = kid.GetComponent<Collision3D>();
                if (box == null) { continue; }
                int layer = box.GetLayer();
                if (layer == headLayer) {
                    Bounds hb = box.GetBounds();
                    headC = hb.Center;
                    headR = hb.Size.X * 0.5;
                    haveHead = true;
                } else if (layer == bodyLayer) {
                    Bounds bb = box.GetBounds();
                    bodyC = bb.Center;
                    bodyR = Math.Min(bb.Size.X, bb.Size.Z) * 0.5;
                    bodyHalf = Math.Max(bb.Size.Y * 0.5 - bodyR, 0.0);     // half the length of the capsule's axis
                    haveBody = true;
                }
            }

            if (!haveBody) { continue; }                               // the magnet pulls to the body only
            Vector3 point = bodyC;
            float dx = point.X - eye.X;
            float dy = point.Y - eye.Y;
            float dz = point.Z - eye.Z;
            float d = Math.Sqrt(dx * dx + dy * dy + dz * dz);
            if (d < 0.05 || dx * f.X + dy * f.Y + dz * f.Z <= 0.0) { continue; }    // on top of the eye, or behind it

            // is the crosshair inside the head hit-box? (a head the aim is already on is held a little wider, so it does not flicker at the rim)
            bool onHead = false;
            if (haveHead && headR > 0.01) {
                float limit = headR;
                if (e == lastTarget && lastTargetHead) { limit = headR * headHold; }
                onHead = RayDistance(eye, f, headC.X, headC.Y, headC.Z) <= limit;
            }
            // ... or inside the body hit-box? (the capsule's axis sampled along its length: closer than its radius)
            bool onBody = false;
            if (!onHead && bodyR > 0.01) {
                float bodyLimit = bodyR;
                if (e == lastTarget && !lastTargetHead) { bodyLimit = bodyR * bodyHold; }
                for (int s = 0; s <= 4 && !onBody; s++) {
                    float y = bodyC.Y + bodyHalf * (s * 0.5 - 1.0);
                    onBody = RayDistance(eye, f, bodyC.X, y, bodyC.Z) <= bodyLimit;
                }
            }
            // ... or NEAR it: how close (metres) the view ray passes to any point of the enemy's height, from the feet to headMargin above the head
            float yLow = bodyC.Y - bodyHalf - bodyR;
            float yHigh = bodyC.Y + bodyHalf + bodyR;
            if (haveHead) { yHigh = Math.Max(yHigh, headC.Y + headR); }
            yHigh += headMargin;
            float near = 1000000.0;
            for (int s = 0; s <= 7; s++) {
                float y = yLow + (yHigh - yLow) * (s / 7.0);
                near = Math.Min(near, RayDistance(eye, f, bodyC.X, y, bodyC.Z));
            }
            float reachM = Math.Max(Math.Min(acquireRadius, d * Math.Tan(Math.ToRadians(maxConeDeg))), bodyR);    // up close the angle caps the radius
            if (e == lastTarget) { reachM = reachM * coneHold; }
            bool acquired = onHead || onBody || near <= reachM;
            if (!acquired) { continue; }                               // the crosshair is not near this enemy: nothing to assist
            float prox = 1.0;                                          // 1 = on the target, 0 = at the edge of the acquisition area
            if (!onHead && !onBody) { prox = Math.Clamp(1.0 - near / reachM, 0.0, 1.0); }

            float yawTo = Math.Atan2(dx, -dz);
            float pitchTo = -Math.Asin(Math.Clamp(dy / d, -1.0, 1.0));
            if (e == lockedNode) {                                     // remember the locked one: it may be kept against a closer challenger
                lkFound = true; lkHead = onHead; lkDist = d; lkYaw = yawTo; lkPitch = pitchTo; lkProx = prox;
            }
            float score = near / d;                                    // the angle (rad) between the view ray and the enemy: smaller is better
            if (e == lockedNode) { score = score * lockBias; }
            if (score < bestScore) {
                bestScore = score; best = e; bestHead = onHead;
                bestDist = d; bestYaw = yawTo; bestPitch = pitchTo; bestProx = prox;
            }
        }

        // target acquisition: a locked target stays for lockTime seconds even if a challenger is now closer to the crosshair
        if (lockedNode != null && best != lockedNode && lockTimer > 0.0 && lkFound) {
            best = lockedNode; bestHead = lkHead; bestDist = lkDist; bestYaw = lkYaw; bestPitch = lkPitch; bestProx = lkProx;
        } else if (best != lockedNode) {
            lockedNode = best;
            lockTimer = lockTime;
        }
        lockTimer = Math.Max(lockTimer - dt, 0.0);

        lastTarget = best;
        lastTargetHead = bestHead;
        TargetIsHead = bestHead;

        // the assist needs the weapon's aim assist on. FORCEFUL while the fire stick is held (or scoped); otherwise only the gentle magnetism, and only
        // when the crosshair is already well on the target (nothing may drift on its own away from it)
        bool triggered = (fireStick != null && fireStick.Held()) || (scopeBtn != null && scopeBtn.On);
        if (triggered) { triggerTime += dt; } else { triggerTime = 0.0; }
        float reach = Math.Max(W().AimRange(), nearDist + 0.1);
        float far01 = Math.Clamp((bestDist - nearDist) / (reach - nearDist), 0.0, 1.0);
        float magnet = 1.0 - far01 * far01 * (3.0 - 2.0 * far01);      // smoothstep: 1 up close, 0 at the weapon's AimRange
        bool assist = best != null && W().AimAssist() && magnet > 0.01;
        bool strong = assist && triggered;
        bool active = strong || (assist && bestProx >= magnetProx);

        // slowdown + friction: published for Camera.Look, eased so they come and go softly
        float wantSlow = 1.0;
        float wantFriction = 0.0;
        if (assist) {
            float p = bestProx * magnet;
            wantSlow = 1.0 - (1.0 - slowMin) * p;
            wantFriction = frictionMax * p;
        }
        float easeFx = Ease(16.0, dt);
        Session.AimSlow += (wantSlow - Session.AimSlow) * easeFx;
        Session.AimFriction += (wantFriction - Session.AimFriction) * easeFx;

        float wantYawVel = 0.0;
        float wantPitchVel = 0.0;
        float yawErrNow = 0.0;
        float pitchErrNow = 0.0;
        float trackYaw = 0.0;
        float trackPitch = 0.0;
        if (active) {
            yawErrNow = WrapAngle(bestYaw - yaw);
            pitchErrNow = bestPitch - pitch;
            float soft = magnetGain * magnet;                          // the gentle magnetism: slight, no minimum
            float strength = soft;
            float cap = magnetMax;
            float floorPull = 0.0;
            if (strong) {                                              // FORCEFUL, eased in so it never jerks the camera as the shot starts
                float ramp = Math.Clamp(triggerTime / rampTime, 0.0, 1.0);
                strength = soft + (W().AimStrength() * magnet * pullBoost - soft) * ramp;   // this weapon's pull (1/s: the angle to the body times it), faded by distance
                cap = magnetMax + (maxSpeed - magnetMax) * ramp;
                floorPull = minPull * magnet * ramp;
            }
            if (Math.Abs(yawErrNow) > deadAngle) {
                float v = Math.Min(Math.Max(Math.Abs(yawErrNow) * strength, floorPull), cap);
                if (yawErrNow < 0.0) { v = -v; }
                wantYawVel = v;
            }
            if (Math.Abs(pitchErrNow) > deadAngle) {
                float v = Math.Min(Math.Max(Math.Abs(pitchErrNow) * strength, floorPull), cap);
                if (pitchErrNow < 0.0) { v = -v; }
                wantPitchVel = v;
            }
            // the player's own turn wins: turning away from the target cancels the pull, turning toward it adds to it
            if (userYawVel * yawErrNow < 0.0) { wantYawVel *= 1.0 - Math.Clamp(Math.Abs(userYawVel) / userFade, 0.0, 1.0); }
            if (userPitchVel * pitchErrNow < 0.0) { wantPitchVel *= 1.0 - Math.Clamp(Math.Abs(userPitchVel) / userFade, 0.0, 1.0); }

            // tracking: the same target as last frame -> follow how far its direction moved (a share of it, by AimStrength)
            if (strong && haveBest && best == lastTarget2 && bestHead == lastBestHead) {
                float gain = Math.Clamp(strength * trackPerStrength, 0.0, 1.0);
                trackYaw = Math.Clamp(WrapAngle(bestYaw - lastBestYaw), -0.05, 0.05) * gain;
                trackPitch = Math.Clamp(bestPitch - lastBestPitch, -0.05, 0.05) * gain;
            }
        }
        if (active) {
            lastBestYaw = bestYaw;
            lastBestPitch = bestPitch;
            lastTarget2 = best;
            lastBestHead = bestHead;
            haveBest = true;
        } else {
            haveBest = false;
            lastTarget2 = null;
        }

        // the pull is a velocity that is eased toward what is wanted, so it starts and stops softly and the player's drag blends in
        float ease = Ease(14.0, dt);
        assistYawVel += (wantYawVel - assistYawVel) * ease;
        assistPitchVel += (wantPitchVel - assistPitchVel) * ease;
        float stepYaw = assistYawVel * dt;
        float stepPitch = assistPitchVel * dt;
        if (active) {                                              // never past the point
            if (Math.Abs(stepYaw) > Math.Abs(yawErrNow)) { stepYaw = yawErrNow; }
            if (Math.Abs(stepPitch) > Math.Abs(pitchErrNow)) { stepPitch = pitchErrNow; }
        }
        stepYaw += trackYaw;
        stepPitch += trackPitch;
        if (stepYaw != 0.0 || stepPitch != 0.0) {
            camera.Yaw = yaw + stepYaw;
            camera.Pitch = Math.Clamp(pitch + stepPitch, minPitch, maxPitch);
        }
        lastYaw = camera.Yaw;
        lastPitch = camera.Pitch;
        haveLast = true;
    }
}
