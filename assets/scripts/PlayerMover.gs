package AlphaGame;

import AlphaEngine;

// =============================================================================
// PlayerMover.gs — the complete player controller (the native PlayerScript is gone).
//
// Tuning lives on the field declarations: the script supplies the default, and the host
// overrides it for [Export] fields — first the <Param> elements of the player's scene <Script>, then the
// engine data path named in the attribute (see registerExports in engine/ScriptBindings.cpp).
//   walkSpeed sprintSpeed jumpForce maxHp
//   coyoteTime jumpBuffer
//   unstickRadius      how far the "I'm stuck" search looks for free space
//   debugPhysics       true = log grounded/step/unstick events to logcat
//
// MOVEMENT MODEL
//   This script never moves the body: it writes the horizontal part of character.Velocity (the stick, smoothed) and a
//   jump speed. The engine integrates Velocity every fixed step: gravity changes velocity.y, the capsule slides along
//   walls, lands on floors and stops under ceilings, and IsOnFloor() is the grounded state.
//
// Attached by the scene file: a <Script alpha:src="res://scripts/PlayerMover.gsrc"/> on the node.
// =============================================================================
public class PlayerMover : NodeScript {
    private Camera3D camera;
    Node3D me;
    Character3D character;
    Mesh3D mesh;
    private Weapon weapon;                    // the Weapon node (script on the capsule in the player's hand)

    // input comes from the UI widgets (bound by id in Awake) — the engine has no game-specific input natives
    private Joystick moveStick;
    private Joystick fireStick;
    private ProgressBar hpBar;
    private ProgressBar vestBar;                 // HUD: the vest / helmet durability next to the HP bar
    private ProgressBar helmetBar;
    private ArmorSet armor = new ArmorSet();     // what the player wears (CharacterData / ParticipantData)
    private int shownVest = -1;
    private int shownHelmet = -1;
    private int shownHp = -1;     // last value drawn on the HP bar
    private Button jumpBtn;
    private Button sprintBtn;

    // ── tuning ([Export] = overridable from <Param> elements of the scene <Script> / engine data) ──
    private float walkSpeed = 4.5;
    private float sprintSpeed = 8.0;
    private float accelTime = 0.18;         // seconds to reach full speed from standing (Characters/<Id>.toml Acceleration); stopping takes 60% of it
    private float jumpForce = 5.2;
    private int maxHp = 100;
    private float coyoteTime = 0.10;
    private float jumpBuffer = 0.12;
    private float unstickRadius = 6.0;
    private bool debugPhysics = false;

    // ── state ────────────────────────────────────────────────────────────────
    private float velX = 0.0;
    private float carryX = 0.0;              // the horizontal velocity the body had on the ground: what a jump carries into the air
    private float carryZ = 0.0;
    private float moveIntentX = 0.0;       // the velocity the stick asked for this step (m/s): the heading the body faces (ApplyFacing)
    private float moveIntentZ = 0.0;
    private float stickDeadZone = 0.12;      // stick travel below this is ignored
    // character rotation: with the stick within facingLimit degrees either side of the camera's forward (the NW..NE arc) the BODY turns to face
    // where the stick points. Past that arc it STRAFES: the body keeps facing the camera, the strafe / back-walk animation plays and the speed
    // drops (to backSpeedMin x straight back). With no stick, in the air, aiming or firing it faces the camera's forward.
    // All turning is an exponential ease, frame-rate independent: angle += difference * (1 - e^(-rate * dt)).
    [Export("move.facingLimit")]  private float facingLimit = 60.0;    // degrees either side of the camera forward (NW..NE = -60..60): inside it the body turns to the stick, beyond it it strafes
    [Export("move.turnRate")]     private float turnRate = 14.0;       // ease rate (1/s) of the body turning toward the stick
    [Export("move.aimTurnRate")]  private float aimTurnRate = 24.0;    // ease rate of the body following the camera
    [Export("move.strafeSpeed")]  private float strafeSpeed = 0.65;    // speed factor the moment the body strafes (the stick is past the arc) ...
    [Export("move.backSpeedMin")] private float backSpeedMin = 0.5;    // ... falling to this when the stick points straight away from the camera
    [Export("move.faceStickWhileFiring")] private bool faceStickWhileFiring = false;   // false: firing / aiming keeps the body on the camera's forward
    private float facingHysteresis = 2.0;   // degrees: keeps the arc edge from flickering when the stick rests on it
    private bool faceMove = false;           // the body is facing the stick (inside the arc) rather than the camera: hysteresis so the arc's edge does not flicker
    private float fallSpeed = 0.0;           // how fast we were falling (m/s) before the last step: the landing impact
    private float velZ = 0.0;
    private bool  grounded = false;
    private bool  alive = true;
    private float coyote = 0.0;
    private float jumpBufferLeft = 0.0;
    private float invTimer = 0.0;
    private float stepTimer = 0.0;
    private bool  fallPlayed = false;
    private int   stuckTicks = 0;
    private int   lostTicks = 0;
    Vector3 spawnPos = Vector3{};
    private float spawnYaw = 0.0;           // the heading it spawned with (degrees): the camera looks that way after a respawn
    private float respawnDelay = 3.0;       // seconds from elimination to the respawn (CharacterData.RespawnDelay)
    private float respawnLeft = 0.0;        // > 0 while eliminated: the countdown
    private int shownCount = -1;
    private Button respawnBtn = null;       // the pop-up (HUD button "respawn-btn"): shows the countdown

    // computed property: horizontal speed in m/s
    private float Speed { get { return Math.Sqrt(velX * velX + velZ * velZ); } }

    // The tunables are the character's data (Characters/<Id>.toml), not engine data.
    private void ApplyData(CharacterData d) {
        if (d == null) { return; }
        walkSpeed = d.WalkSpeed;
        sprintSpeed = d.SprintSpeed;
        jumpForce = d.JumpForce;
        accelTime = d.Acceleration;
        maxHp = d.Hp;
        respawnDelay = d.RespawnDelay;
        coyoteTime = d.CoyoteTime;
        jumpBuffer = d.JumpBuffer;
        unstickRadius = d.UnstickRadius;
        debugPhysics = d.DebugPhysics;
    }

    public void Awake() {
        me = Node;
        ApplyData(Match.CharacterOf(me));
        ParticipantData self = Match.ParticipantOf(me);
        if (self != null && self.Hp > 0) { maxHp = self.Hp; }
        camera = GetComponent<Camera3D>();
        character = GetComponent<Character3D>();
        mesh = GetComponent<Mesh3D>();
        moveStick = GetComponent<Joystick>("move-joystick");
        fireStick = GetComponent<Joystick>("fireJoy");
        jumpBtn = GetComponent<Button>("btn-jump");
        sprintBtn = GetComponent<Button>("btn-sprint");
        hpBar = GetComponent<ProgressBar>("hpBar");
        respawnBtn = GetComponent<Button>("respawn-btn");
        vestBar = GetComponent<ProgressBar>("vestBar");
        helmetBar = GetComponent<ProgressBar>("helmetBar");
        armor = ArmorSet.For(Match.CharacterOf(me), Match.ParticipantOf(me));

        character.Health = maxHp;
    }

    public void Start() {
        spawnPos = transform.Position;
        spawnYaw = transform.Rotation.Y;
        Session.PlayerAlive = true;
        Node3D weaponNode = Scene.Find("PlayerWeapon");
        if (weaponNode != null) { weapon = weaponNode.GetComponent<Weapon>(); }
        if (weapon == null) { Debug.Log("PlayerMover: no Weapon node with Weapon.gs in the scene"); }
        OnPlayerSpawned();
        if (sprintBtn == null) { Debug.Log("PlayerMover: btn-sprint NOT FOUND"); }
        if (fireStick == null) { Debug.Log("PlayerMover: fireJoy NOT FOUND"); }
        if (moveStick == null) { Debug.Log("PlayerMover: move-joystick NOT FOUND"); }
    }

    // fills the HP bar (HUD widget "hpBar"); only touches it when the value changed
    private void ShowHp(int hp) {
        if (hpBar == null) { return; }
        if (hp == shownHp) { return; }
        shownHp = hp;
        float frac = 0.0;
        if (maxHp > 0) { frac = hp * 1.0 / maxHp; }
        hpBar.SetProgressAnimated(frac, 1.0);
    }

    // The engine moved the body last step (slide + gravity, from character.Velocity): read what happened, BEFORE this step's stick smoothing
    public void ReadBody() {
        bool wasGrounded = grounded;
        grounded = character.IsOnFloor();
        Session.Airborne = !grounded;
        Vector3 real = character.GetRealVelocity();      // what we really travelled: a wall costs speed
        velX = real.X;
        velZ = real.Z;
        if (velX * velX + velZ * velZ < 0.0004) {        // pinned against a wall: micro-motion, not movement
            velX = 0.0;
            velZ = 0.0;
        }

        if (grounded) {
            if (!wasGrounded && fallSpeed > 1.0) { Audio.Play("audio/land.wav", 0.8, 1.0, 0.05); }
            fallSpeed = 0.0;
            fallPlayed = false;
        } else {
            fallSpeed = -character.Velocity.Y;
        }
    }

    // ── fixed step: everything that affects the body ─────────────────────────
    public void FixedUpdate(float dt) {
        if (!alive) {
            character.Velocity = Vector3{0.0, 0.0, 0.0};                // colliders are off: it must not fall through the world meanwhile
            return;
        }
        ReadBody();

        if (invTimer > 0.0) { invTimer -= dt; }

        if (weapon != null) { weapon.Pull(dt, IsFiring(), camera.WorldPosition, camera.Forward(), Node); }
        if (Inventory.ThrowQueued) { Inventory.ThrowQueued = false; ThrowThrowable(); }
        TickMovement(dt);
        TickBody(dt);
        TickFootsteps(dt);
        ResolveOverlap();

        character.IsGrounded = grounded;
        ShowHp(character.Health);
    }

    // eliminated: the pop-up counts down from respawnDelay, then the player comes back at the team's spawn point
    private void TickRespawn(float dt) {
        if (alive || respawnLeft <= 0.0) { return; }
        respawnLeft -= dt;
        if (respawnLeft <= 0.0) {
            respawnLeft = 0.0;
            ResetToSpawn();
            return;
        }
        ShowRespawn();
    }

    // the pop-up button: visible while eliminated, its label the seconds left (only rewritten when the number changes)
    private void ShowRespawn() {
        if (respawnBtn == null) { return; }
        int secs = (int)(respawnLeft + 0.99);
        respawnBtn.Visible = true;
        if (secs != shownCount) {
            shownCount = secs;
            respawnBtn.SetLabel($"Respawn in {secs}");
        }
    }

    public void Update(float dt) {
        TickRespawn(dt);
        if (alive) { ApplyFacing(dt); }
        float speed = Math.Sqrt(velX * velX + velZ * velZ);
        AnimStates.Locomotion(me, speed, grounded, IsShooting(), Session.Aiming, MoveRelativeDeg());
    }

    // (the 3D audio listener is updated by Camera.gs, after the final eye position is known)

    // the throwable slot was tapped: the Molotov leaves the chest along the camera's forward (Molotov.gs flies it)
    private void ThrowThrowable() {
        if (!alive || Inventory.Throwables <= 0) { return; }
        Node3D beam = Scene.Find("BulletBeam");
        Molotov molotov = null;
        if (beam != null) { molotov = beam.GetComponent<Molotov>(); }
        if (molotov == null) { return; }
        Vector3 f = camera.Forward();
        Vector3 chest = Node.WorldPosition;
        molotov.Throw(Vector3{chest.X + f.X * 0.6, chest.Y + 1.45, chest.Z + f.Z * 0.6}, f, Node);
        Inventory.Throwables = 0;
    }

    // ── the player's combat: other scripts call TakeDamage / Heal, everything that REACTS is a named handler in this file ───
    // Bullet.gs and Enemy.gs call this when they hit the player.
    // a bullet or a blow: it goes through the armor first (a body hit meets the vest, a headshot the helmet), the rest is TakeDamage
    public void TakeHit(Node3D attacker, int damage, bool head) {
        if (!alive || invTimer > 0.0 || Session.GodMode) { return; }
        TakeDamage(attacker, armor.Absorb(damage, head));
        ShowArmor();
    }

    public ArmorSet Armor() { return armor; }

    // the vest / helmet bars (HUD widgets "vestBar" / "helmetBar"); only touched when the value changed
    private void ShowArmor() {
        int v = (int)(armor.VestFraction() * 100.0 + 0.5);
        int h = (int)(armor.HelmetFraction() * 100.0 + 0.5);
        if (vestBar != null && v != shownVest) { shownVest = v; vestBar.SetProgressAnimated(v / 100.0, 1.0); }
        if (helmetBar != null && h != shownHelmet) { shownHelmet = h; helmetBar.SetProgressAnimated(h / 100.0, 1.0); }
    }

    // damage straight to the health (no armor)
    public void TakeDamage(Node3D attacker, int damage) {
        if (!alive) { return; }
        if (invTimer > 0.0) { return; }
        if (Session.GodMode) { return; }
        int left = character.Health - damage;
        if (left < 0) { left = 0; }
        character.Health = left;

        OnPlayerHit(attacker, damage);
        if (left <= 0) { OnPlayerDeath(attacker); }
    }

    public void Heal(int amount) {
        if (!alive) { return; }
        int h = character.Health + amount;
        if (h > maxHp) { h = maxHp; }
        character.Health = h;
        OnPlayerHealed(amount);
    }

    // the player came into the match: the HP bar shows the full health
    private void OnPlayerSpawned() {
        ShowHp(character.Health);
        ShowArmor();
    }

    // the player took a hit: invulnerability frames, the HP bar, the hurt voice, the camera shake
    private void OnPlayerHit(Node3D attacker, int damage) {
        ShowHp(character.Health);
        Audio.Play("audio/player_hurt.wav", 0.85, 1.0, 0.05);
        camera.Shake(0.3, 0.2);
    }

    private void OnPlayerHealed(int amount) {
        ShowHp(character.Health);
    }

    // the player's health reached zero (`killer` may be null)
    private void OnPlayerDeath(Node3D killer) {
        alive = false;
        Session.PlayerAlive = false;
        Colliders.Set(me, false);                                       // the body catches no shots while it waits to respawn
        if (killer != null) { Feedback.Notify("You were eliminated by " + killer.Name); } else { Feedback.Notify("You were eliminated"); }
        character.Velocity = Vector3{0.0, character.Velocity.Y, 0.0};     // stop sliding; gravity stays the engine's
        mesh.Visible = false;
        ShowHp(0);
        respawnLeft = respawnDelay;
        shownCount = -1;
        ShowRespawn();
        Audio.Play("audio/player_death.wav", 1.0, 1.0, 0.0);
        Audio.DuckMusic(0.1, 1.5);                                      // quiet while eliminated; the respawn brings it back
        Debug.Log("Player died");
    }

    public void ResetToSpawn() {
        character.Teleport(spawnPos);
        velX = 0.0;
        velZ = 0.0;
        grounded = false;
        stuckTicks = 0;
        lostTicks = 0;
        alive = true;
        Session.PlayerAlive = true;
        Colliders.Set(me, true);
        transform.Rotation = Vector3{0.0, spawnYaw, 0.0};
        camera.Yaw = 3.14159265 - Math.ToRadians(spawnYaw);             // the camera looks the way the player spawned facing
        Audio.UnduckMusic(1.5);
        character.Health = maxHp;
        mesh.Visible = true;
        armor = ArmorSet.For(Match.CharacterOf(me), Match.ParticipantOf(me));
        shownVest = -1;
        shownHelmet = -1;
        invTimer = 1.5;                         // a short spawn protection
        respawnLeft = 0.0;
        if (respawnBtn != null) { respawnBtn.Visible = false; }
        OnPlayerSpawned();
        Debug.Log("Player reset to spawn");
    }

    // ── input, read from the widgets ─────────────────────────────────────────
    private bool IsSprinting() { return sprintBtn != null && sprintBtn.On; }     // the sprint button's toggle state
    // the SHOOTING animation: the fire stick is held AND the weapon can actually shoot (not reloading, magazine not empty)
    private bool IsShooting() { return IsFiring() && weapon != null && !weapon.Reloading() && weapon.AmmoMag() > 0; }
    private bool IsFiring() { return fireStick != null && fireStick.Held(); }        // a finger is on the fire stick
    // The move stick alone, as (x, 0, z): stick right = +x, stick down = +z (so forward = -z). ANALOG: how far it is pushed is how fast we
    // walk - a dead zone first (a resting thumb is no input), then the remaining 0..1 travel scales the speed.
    private Vector3 ReadStick() {
        if (moveStick == null) { return Vector3{}; }
        Vector3 mv = Vector3{moveStick.AxisX(), 0.0, moveStick.AxisY()};
        float mag = Math.Sqrt(mv.X * mv.X + mv.Z * mv.Z);
        if (mag > 1.0) { mv = mv * (1.0 / mag); mag = 1.0; }
        if (mag < stickDeadZone) { return Vector3{}; }
        if (mag < 1.0) { mv = mv * (((mag - stickDeadZone) / (1.0 - stickDeadZone)) / mag); }
        return mv;
    }

    // ── horizontal movement ──────────────────────────────────────────────────
    public void TickMovement(float dt) {
        Vector3 sv = ReadStick();
        float spd = walkSpeed;
        if (IsSprinting()) { spd = sprintSpeed; }

        // stick -> world, relative to where the camera looks
        float cy = camera.Yaw;
        float c = Math.Cos(cy);
        float s = Math.Sin(cy);
        float tx = 0.0;
        float tz = 0.0;
        if (grounded) {
            Vector3 mv = sv;
            if (IsSprinting()) { mv = Vector3{0.0, 0.0, -1.0}; }      // on the ground sprint is an auto-run: full forward along the view
            tx = (mv.X * c - mv.Z * s) * spd;
            tz = (mv.X * s + mv.Z * c) * spd;
            float turnFactor = TurnSpeedFactor(tx, tz);
            tx *= turnFactor;
            tz *= turnFactor;
            carryX = tx;
            carryZ = tz;
        } else if (Math.Abs(sv.X) + Math.Abs(sv.Z) > 0.0) {
            tx = (sv.X * c - sv.Z * s) * spd;                          // in the air the stick steers (at the walk or the sprint speed)
            tz = (sv.X * s + sv.Z * c) * spd;
            float airFactor = TurnSpeedFactor(tx, tz);
            tx *= airFactor;
            tz *= airFactor;
        } else {
            // no stick in the air: the body keeps the heading it jumped with. Sprint speeds it up ALONG that heading - never toward the camera.
            tx = carryX;
            tz = carryZ;
            float cm = Math.Sqrt(carryX * carryX + carryZ * carryZ);
            if (cm > 0.001 && IsSprinting()) {
                tx = carryX / cm * sprintSpeed;
                tz = carryZ / cm * sprintSpeed;
            }
        }

        // The velocity eases toward the stick's velocity (tx, tz): full speed takes accelTime seconds, stopping 60% of that - a start and a stop
        // with a little weight instead of a snap, and a stick flick no longer jerks the body. Reversing runs through the same ramp.
        float fullSpeed = Math.Max(sprintSpeed, walkSpeed);
        float wantMag = Math.Sqrt(tx * tx + tz * tz);
        float haveMag = Math.Sqrt(velX * velX + velZ * velZ);
        float rampTime = Math.Max(accelTime, 0.01);
        if (wantMag < haveMag) { rampTime = rampTime * 0.6; }
        float maxStep = fullSpeed / rampTime * dt;
        float ex = tx - velX;
        float ez = tz - velZ;
        float gap = Math.Sqrt(ex * ex + ez * ez);
        if (gap <= maxStep) {
            velX = tx;
            velZ = tz;
        } else {
            velX += ex / gap * maxStep;
            velZ += ez / gap * maxStep;
        }

        // Where the body GOES is the stick's heading (above); where it FACES is worked out separately in ApplyFacing, so a stick flick never
        // snaps the body around. This only remembers the heading of the movement.
        moveIntentX = tx;
        moveIntentZ = tz;
    }

    // degrees -> (-180, 180]
    private float WrapDeg(float a) {
        while (a > 180.0) { a -= 360.0; }
        while (a <= -180.0) { a += 360.0; }
        return a;
    }

    // where the camera looks, as the heading the body's rotation uses (degrees)
    private float CameraHeading() {
        float cy = camera.Yaw;
        return Math.ToDegrees(Math.Atan2(Math.Sin(cy), -Math.Cos(cy)));
    }

    // 1 while the movement stays within facingLimit of the camera; beyond it (a strafe) the speed is cut to strafeSpeed at once, then falls off
    // with the angle (linearly, to backSpeedMin when the movement is straight away from the camera).
    private float TurnSpeedFactor(float tx, float tz) {
        if (tx * tx + tz * tz < 0.0001) { return 1.0; }
        float diff = Math.Abs(WrapDeg(Math.ToDegrees(Math.Atan2(tx, tz)) - CameraHeading()));
        float excess = diff - facingLimit;
        if (excess <= 0.0) { return 1.0; }
        float t = Math.Clamp(excess / (180.0 - facingLimit), 0.0, 1.0);
        return strafeSpeed - (strafeSpeed - backSpeedMin) * t;
    }

    // Where the body should face (a heading, degrees) and how fast it turns there.
    //   stick inside the arc (NW..NE), on the ground: the stick's own heading;   everything else: the camera's forward.
    private void ApplyFacing(float dt) {
        float camH = CameraHeading();
        float target = camH;
        float rate = aimTurnRate;
        bool moving = Math.Abs(moveIntentX) + Math.Abs(moveIntentZ) >= 0.08;
        bool free = !IsFiring() && !Session.Aiming;
        if (moving && grounded && (free || faceStickWhileFiring)) {
            float moveH = Math.ToDegrees(Math.Atan2(moveIntentX, moveIntentZ));
            float rel = Math.Abs(WrapDeg(moveH - camH));
            float limit = facingLimit;
            if (faceMove) { limit = facingLimit + facingHysteresis; } else { limit = facingLimit - facingHysteresis; }    // hysteresis around the arc's edge
            faceMove = rel <= limit;
            if (faceMove) { target = moveH; rate = turnRate; }
        } else {
            faceMove = false;
        }
        Vector3 rot = transform.Rotation;
        float cur = rot.Y;
        float delta = WrapDeg(target - cur);
        if (Math.Abs(delta) < 0.01) { return; }
        float k = 1.0 - Math.Pow(2.718281828, -rate * dt);
        transform.Rotation = Vector3{rot.X, cur + delta * k, rot.Z};
    }

    // the heading of the movement relative to the camera's forward, degrees: 0 forward, + left, - right, 180 back. 0 while the body faces the
    // stick (inside the arc: plain walk / run) or when still; outside the arc it is what picks the strafe / back-walk animation.
    private float MoveRelativeDeg() {
        if (faceMove || Math.Abs(moveIntentX) + Math.Abs(moveIntentZ) < 0.08) { return 0.0; }
        return WrapDeg(Math.ToDegrees(Math.Atan2(moveIntentX, moveIntentZ)) - CameraHeading());
    }

    // ── body: jump, then hand the stick velocity to the engine ───────────────────
    public void TickBody(float dt) {
        if (jumpBtn != null && jumpBtn.ConsumeClick()) {
            jumpBufferLeft = jumpBuffer;
        } else {
            if (jumpBufferLeft > 0.0) { jumpBufferLeft -= dt; }
        }
        if (grounded) {
            coyote = coyoteTime;
        } else {
            if (coyote > 0.0) { coyote -= dt; }
        }

        float vy = character.Velocity.Y;
        if (jumpBufferLeft > 0.0 && (grounded || coyote > 0.0)) {
            vy = jumpForce;
            grounded = false;
            coyote = 0.0;
            jumpBufferLeft = 0.0;
            Audio.Play("audio/jump.wav", 0.8, 1.0, 0.0);
        }

        // Only the stick-driven part is ours: gravity and the move are the engine's (it integrates Velocity every fixed step)
        character.Velocity = Vector3{velX, vy, velZ};
    }

    public void TickFootsteps(float dt) {
        bool moving = Math.Abs(velX) + Math.Abs(velZ) > 0.3;
        if (!moving || !grounded) {
            stepTimer = 0.0;
            return;
        }
        float interval = 0.5;
        if (IsSprinting()) { interval = 0.3; }
        stepTimer += dt;
        if (stepTimer >= interval) {
            stepTimer = 0.0;
            Audio.Play("audio/footstep.wav", 0.55, 1.0, 0.06);
        }
    }

    // ── depenetration + "I'm stuck" recovery ─────────────────────────────────
    // PushOut() resolves normal contacts every step. Only if the capsule is STILL
    // embedded afterwards (a pinch between a ceiling and a wall, a bad spawn, a
    // moving object) do we count it as stuck, and after a few steps teleport to the
    // nearest free spot. (Replaces the old "ghost mode", which switched collision
    // off while in contact — so merely leaning on a wall for a moment let you sink in.)
    public void ResolveOverlap() {
        character.PushOut();
        if (character.IsOverlapping()) {
            stuckTicks++;
            lostTicks++;
            if (stuckTicks >= 4) {
                stuckTicks = 0;
                Vector3 was = transform.Position;
                if (character.Unstick(unstickRadius)) {
                    character.Velocity = Vector3{character.Velocity.X, 0.0, character.Velocity.Z};
                    grounded = false;
                    Debug.Log($"unstuck from ({was.X}, {was.Y}, {was.Z})");
                    lostTicks = 0;
                }
            }
            if (lostTicks >= 150) {
                // no free space found for 3 s: fail-safe, go back to the spawn point
                lostTicks = 0;
                character.Teleport(spawnPos);
                velX = 0.0;
                velZ = 0.0;
                Debug.Log("player trapped, returned to spawn");
            }
        } else {
            stuckTicks = 0;
            lostTicks = 0;
        }
    }
}
