package AlphaGame;

import AlphaEngine;
import lang;

// =============================================================================
// Enemy.gs - the AI brain of every AI Character3D (enemies and AI teammates alike).
//
// It is attached to each AI character by role: a <Script alpha:role="ai"> in the scene file adds it to every Character3D whose
// controller is AI, so adding a bot to game.data's participants is all it takes - no per-name entry.
//
// A bot is armed (CharacterData.Weapon: rate of fire, magazine, reload time, range, sound come from that WeaponData) and fights like this:
//   Patrol  wander around the spawn point; a hostile it can see (or that comes very close) starts the fight
//   Chase   run (RunSpeed) toward the target; it shoots on the move as soon as it has a line of sight
//   Combat  face the target, fire bursts, now and then walk to a new firing spot (it only ever moves the way it faces: no sideways slide)
//   Cover   when its health is low or the magazine is empty: run to a spot the target cannot see, hide there (reloading), then come back
//   Dead
// Hostile = a different team, or no team (team 0 fights everybody). A shot is the same hitscan the player uses (Bullet.Hitscan), so the
// victim's own script applies armor, headshots and death. Movement is Character3D.Velocity (the engine slides and applies gravity).
// =============================================================================
// The AI brain's state machine.
public enum EnemyState {
    Patrol,     // wander around the spawn point
    Chase,      // a hostile is known: run at it (and shoot when it is in sight)
    Combat,     // face the target, fire bursts, now and then walk to a new firing spot (it never slides sideways)
    Cover,      // run to a hiding spot and wait there (reload)
    Dead
}

public class Enemy : NodeScript {
    private int maxHp = 200;
    private ArmorSet armor = new ArmorSet();     // the vest and helmet this enemy wears (CharacterData / ParticipantData)
    private float detectionRange = 30.0;         // how far it sees a target
    private float attackRange = 12.0;            // the distance it fights from
    private float chaseSpeed = 2.8;
    private float runSpeed = 5.0;
    private float patrolSpeed = 1.4;
    private float patrolRadius = 5.0;
    private int attackDamage = 6;                // damage of one bullet
    private float attackCooldown = 1.0;          // pause between bursts
    private float acceleration = 0.18;           // share of the gap to the wanted speed closed per 1/50 s
    private float turnSpeed = 220.0;            // degrees per SECOND the body can turn (it never moves faster than it faces)
    private float aimSpreadDeg = 2.5;
    private int burstShots = 3;
    private float reactionTime = 0.7;
    private float coverHealth = 0.4;
    private float coverTime = 3.0;
    private float coverRadius = 9.0;
    private float respawnDelay = 3.0;          // seconds from elimination to coming back at the spawn point
    private float respawnLeft = 0.0;

    // the weapon (WeaponData)
    private string weaponName = "Rifle";
    private float rof = 10.0;                    // rounds per second
    private int magazineSize = 30;
    private float reloadTime = 2.0;
    private float weaponRange = 200.0;
    private float headshotMult = 2.0;
    private string muzzleSound = "audio/gun.wav";
    private float muzzleVolume = 1.0;

    private float eyeHeight = 1.55;              // where its shots start / what it sees from (metres above the feet)
    private float targetHeight = 1.2;            // where it aims on a target (the chest)
    private int worldMask = 1;                   // physics layer 0: only the world blocks a line of sight

    private EnemyState state = EnemyState.Patrol;
    Node3D me = null;
    private string blocker = "";                // what the last failed line of sight ran into (the [AI] diagnostic)
    private float diagLeft = 0.0;
    private float hearRange = 35.0;              // a hostile player firing within this many metres is heard: it alerts the bot without a line of sight
    private string myName = "Enemy";             // its node name, read once in Awake (the kill message names it)
    Character3D body = null;
    Node3D muzzle = null;                        // the Muzzle node of the weapon in its hand (EnemyWeapon.gs), null = it shoots from the chest
    Bullet shots = null;
    private string group = "enemy";              // only the "enemy" group has voices; teammates are silent

    private float velX = 0.0;
    private float velZ = 0.0;
    private float wantX = 0.0;
    private float wantZ = 0.0;
    private bool grounded = false;
    private float patrolTimer = 0.0;
    private float stepTimer = 0.0;
    private float voiceCooldown = 0.0;
    private float duckTimer = 0.0;

    private int ammo = 30;
    private float reloadLeft = 0.0;
    private float shotTimer = 0.0;
    private float pauseLeft = 0.0;
    private int burstLeft = 4;
    private float reactLeft = 0.0;
    private float firedAnim = 0.0;               // > 0 for a moment after a shot: the shooting animation
    // human-like aim: the aim point TRAILS the target, starts off it and settles while the target stays in sight; the scatter of a shot grows
    // when the shooter moves, the target is far, or the burst is long
    private float aimTrackRate = 3.0;            // the aim point closes half its gap to the target this many times a second
    private float aimStartError = 1.6;           // metres the first aim at a newly seen target is off
    private float aimSettleTime = 1.5;           // seconds in sight until the aim has settled
    private Vector3 aimPoint = Vector3{0.0, 0.0, 0.0};
    private bool aimValid = false;
    private float aimTime = 0.0;
    private float aimBlind = 0.0;                // seconds the target has been out of sight
    private float idleLeft = 0.0;                // standing still (patrol pause)
    private float lookYaw = 0.0;
    private float holdLeft = 1.5;                // combat: seconds until the next reposition
    private float repoLeft = 0.0;                // > 0 while it walks to a new firing spot
    private Vector3 repoPoint = Vector3{0.0, 0.0, 0.0};
    private float hideLeft = 0.0;
    private float coverGiveUp = 0.0;
    private float coverCooldown = 0.0;
    Vector3 coverPoint;
    Character3D current = null;                  // the target it is fighting (re-chosen every 0.3 s)
    private float retargetLeft = 0.0;
    Vector3 spawnPoint;                          // where it started: it comes back here after an elimination
    private float animSpeed = 0.0;               // the speed it REALLY moves at (smoothed): the animation follows this, not the wanted speed
    Vector3 patrolCenter;
    Vector3 patrolTarget;

    public void Awake() {
        me = Node;
        string nm = me.Name;
        if (nm != null && nm != "") { myName = nm; }
        ApplyData(Match.CharacterOf(me));
        ApplyParticipant(Match.ParticipantOf(me));
        ApplyWeapon(Assets.LoadDataObject<WeaponData>(weaponName));
        armor = ArmorSet.For(Match.CharacterOf(me), Match.ParticipantOf(me));
        body = GetComponent<Character3D>();
        if (body.Health <= 0) { body.Health = maxHp; }
        // the team comes from the participant: Match.Spawn writes Character3D.Team only after this Awake has run
        ParticipantData me2 = Match.ParticipantOf(me);
        int team = body.Team;
        if (me2 != null) { team = me2.Team; }
        if (!Roles.Hostile(team, Roles.LocalTeam())) { group = "teammate"; }
        ammo = magazineSize;
        burstLeft = burstShots;
    }

    // The tunables are the character's data (Characters/<Id>.toml), not engine data.
    private void ApplyData(CharacterData d) {
        if (d == null) { return; }
        maxHp = d.Hp;
        weaponName = d.Weapon;
        detectionRange = d.DetectionRange;
        attackRange = d.AttackRange;
        chaseSpeed = d.ChaseSpeed;
        runSpeed = d.RunSpeed;
        patrolSpeed = d.PatrolSpeed;
        patrolRadius = d.PatrolRadius;
        attackDamage = d.AttackDamage;
        attackCooldown = d.AttackCooldown;
        acceleration = d.Acceleration;
        turnSpeed = d.TurnSpeed;
        aimSpreadDeg = d.AimSpreadDeg;
        burstShots = d.BurstShots;
        if (burstShots < 1) { burstShots = 1; }
        reactionTime = d.ReactionTime;
        coverHealth = d.CoverHealth;
        coverTime = d.CoverTime;
        coverRadius = d.CoverRadius;
        respawnDelay = d.RespawnDelay;
    }

    // The participant's own AI values (Participants/<Name>.toml) override the character's; 0 = keep the default.
    private void ApplyParticipant(ParticipantData p) {
        if (p == null) { return; }
        if (p.DetectionRange > 0.0) { detectionRange = p.DetectionRange; }
        if (p.AttackRange > 0.0) { attackRange = p.AttackRange; }
        if (p.ChaseSpeed > 0.0) { chaseSpeed = p.ChaseSpeed; }
        if (p.PatrolSpeed > 0.0) { patrolSpeed = p.PatrolSpeed; }
        if (p.PatrolRadius > 0.0) { patrolRadius = p.PatrolRadius; }
        if (p.AttackCooldown > 0.0) { attackCooldown = p.AttackCooldown; }
        if (p.AttackDamage > 0) { attackDamage = p.AttackDamage; }
        if (p.Hp > 0) { maxHp = p.Hp; }
    }

    private void ApplyWeapon(WeaponData w) {
        if (w == null) {
            Debug.Warn("Enemy: no WeaponData '" + weaponName + "' (assets/Weapons/): using the defaults");
            return;
        }
        rof = Math.Max(w.Rof, 0.5);
        magazineSize = w.MagazineSize;
        if (magazineSize < 1) { magazineSize = 1; }
        reloadTime = w.ReloadTime;
        weaponRange = w.Range;
        headshotMult = w.HeadshotMult;
        muzzleSound = w.MuzzleSound;
        muzzleVolume = w.MuzzleVolume;
    }

    // EnemyWeapon.gs (on the hand) reports the weapon model's Muzzle node once the model is in the hand
    public void SetMuzzle(Node3D m) { muzzle = m; }
    public string WeaponName() { return weaponName; }

    public void Start() {
        spawnPoint = transform.Position;
        patrolCenter = transform.Position;
        if (group == "enemy") {                  // every enemy of the local player wears a red outline (it shows through the shell around its silhouette)
            Mesh3D skin = GetComponent<Mesh3D>();
            if (skin != null) {
                skin.OutlineColor = Vector3{1.0, 0.08, 0.05};
                skin.OutlineWidth = 0.3;
            }
        }
        patrolTarget = patrolCenter;
        coverPoint = patrolCenter;
        OnEnemySpawned();
    }

    public void FixedUpdate(float dt) {
        ReadBody();
        voiceCooldown -= dt;
        if (duckTimer > 0.0) {                  // before the Dead return: an enemy that dies while the music is ducked must still release it
            duckTimer -= dt;
            if (duckTimer <= 0.0) { Audio.UnduckMusic(0.4); }
        }
        if (state == EnemyState.Dead) {
            body.Velocity = Vector3{0.0, 0.0, 0.0};     // an eliminated body (colliders off) does not fall through the world while it waits
            TickRespawn(dt);
            return;
        }
        TickTimers(dt);

        // the target is re-chosen a few times a second (a scan of every node per bot per step was a needless cost), or at once when it is gone
        retargetLeft -= dt;
        if (current == null || retargetLeft <= 0.0 || current.IsDead || !current.Visible) {
            Character3D before = current;
            current = PickTarget();
            retargetLeft = 0.3;
            // a different target (compared by name: a handle to the same character is not always the same object) restarts the aim; the same one
            // must keep it, or the reaction delay (0.7 s) would be restarted by every re-pick (every 0.3 s) and it would never fire
            bool changed = (before == null) != (current == null);
            if (!changed && before != null && current != null && before.Name != current.Name) { changed = true; }
            if (changed) { aimValid = false; }
        }
        Character3D target = current;
        Vector3 pos = transform.Position;
        Vector3 eye = pos + Vector3{0.0, eyeHeight, 0.0};
        Vector3 tp = pos;
        Vector3 teye = eye;
        float dist = 1000000000.0;
        bool sees = false;
        if (target != null) {
            tp = target.Transform.Position;
            teye = tp + Vector3{0.0, targetHeight, 0.0};
            dist = DistanceXZ(pos, tp);
            // two lines of sight (chest, then head): a trunk or a rock edge rarely covers both
            sees = dist < detectionRange && (CanSee(eye, teye) || CanSee(eye, teye + Vector3{0.0, 0.5, 0.0}));
            if (!sees && dist < detectionRange) {                  // rate-limited diagnostic: why a hostile this close is not seen
                diagLeft -= dt;
                if (diagLeft <= 0.0) {
                    diagLeft = 4.0;
                    Debug.Log($"[AI] {myName} state={state} cannot see {target.Name} at {(int)dist} m: blocked by '{blocker}'");
                }
            }
        }

        wantX = 0.0;
        wantZ = 0.0;

        if (sees) { aimBlind = 0.0; } else { aimBlind += dt; if (aimBlind > 0.6) { aimValid = false; } }
        if (sees && (state == EnemyState.Chase || state == EnemyState.Combat)) { TrackAim(dt, teye); }

        if (state == EnemyState.Patrol) {
            TickPatrol(dt, pos);
            bool heard = target != null && target.IsPlayer && Session.Firing && dist < hearRange;
            if (target != null && (sees || dist < 6.0 || heard)) { OnSpotted(); }
        } else if (state == EnemyState.Chase) {
            TickChase(dt, pos, tp, eye, teye, dist, sees, target != null);
        } else if (state == EnemyState.Combat) {
            TickCombat(dt, pos, tp, eye, teye, dist, sees, target != null);
        } else if (state == EnemyState.Cover) {
            TickCover(dt, pos, teye, target != null);
        }

        float k = 1.0 - Math.Pow(1.0 - acceleration, dt * 50.0);
        velX += (wantX - velX) * k;
        velZ += (wantZ - velZ) * k;
        TickBody(dt);
        TickFootsteps(dt);
        TickAnimation();
    }

    // ── the states ───────────────────────────────────────────────────────────
    private void TickPatrol(float dt, Vector3 pos) {
        if (idleLeft > 0.0) {                                  // a pause: stand, look around slowly
            idleLeft -= dt;
            TurnTo(lookYaw, dt * 0.35);
            return;
        }
        patrolTimer -= dt;
        bool arrived = WalkTo(pos, patrolTarget, patrolSpeed, dt, 0.4);
        if (arrived || patrolTimer <= 0.0) {
            float angle = Random.Value() * Mathf.TwoPi;
            float r = patrolRadius * (0.3 + 0.7 * Random.Value());
            patrolTarget = Vector3{patrolCenter.X + Math.Cos(angle) * r, patrolCenter.Y, patrolCenter.Z + Math.Sin(angle) * r};
            patrolTimer = 4.0 + Random.Value() * 3.0;
            idleLeft = 1.0 + Random.Value() * 2.5;
            lookYaw = transform.Rotation.Y + (Random.Value() - 0.5) * 140.0;
        }
    }

    // a hostile is known: close in at a run, shooting as soon as it is in sight
    private void TickChase(float dt, Vector3 pos, Vector3 tp, Vector3 eye, Vector3 teye, float dist, bool sees, bool hasTarget) {
        if (!hasTarget || dist > detectionRange * 1.5) {
            state = EnemyState.Patrol;
            if (voiceCooldown <= 0.0) {
                Say("voice/enemy_search.wav", 0.85, 20.0, 0.0);
                voiceCooldown = 5.0;
            }
            return;
        }
        if (sees && dist <= attackRange) {
            state = EnemyState.Combat;
            return;
        }
        float speed = runSpeed;
        if (dist < attackRange * 1.5) { speed = chaseSpeed; }
        WalkTo(pos, tp, speed, dt, 0.5);
        if (sees && dist < weaponRange) { TryShoot(eye); }
    }

    // face the target (limited by the turn rate), fire bursts, and every few seconds walk to a new firing spot - facing the way it walks
    private void TickCombat(float dt, Vector3 pos, Vector3 tp, Vector3 eye, Vector3 teye, float dist, bool sees, bool hasTarget) {
        if (!hasTarget) { state = EnemyState.Patrol; return; }
        if (!sees || dist > attackRange * 1.5) { state = EnemyState.Chase; return; }

        if (WantsCover() && FindCover(pos, teye)) {
            state = EnemyState.Cover;
            hideLeft = coverTime;
            coverGiveUp = 5.0;
            repoLeft = 0.0;
            return;
        }
        if (ammo <= 0 && reloadLeft <= 0.0) { reloadLeft = reloadTime; }

        if (repoLeft > 0.0) {
            repoLeft -= dt;
            if (WalkTo(pos, repoPoint, patrolSpeed, dt, 0.5) || repoLeft <= 0.0) {
                repoLeft = 0.0;
                holdLeft = 1.5 + Random.Value() * 2.5;
            }
        } else {
            TurnTo(YawToward(aimPoint.X - pos.X, aimPoint.Z - pos.Z), dt);
            holdLeft -= dt;
            if (holdLeft <= 0.0) { StartReposition(pos, tp, dist); }
        }
        TryShoot(eye);
    }

    // a new firing spot a few metres off: closer when the target is far, away when it is close, otherwise to one side
    private void StartReposition(Vector3 pos, Vector3 tp, float dist) {
        float nx = (tp.X - pos.X) / Math.Max(dist, 0.01);
        float nz = (tp.Z - pos.Z) / Math.Max(dist, 0.01);
        float side = 1.0;
        if (Random.Value() < 0.5) { side = -1.0; }
        float lateral = 2.0 + Random.Value() * 2.0;
        float along = 0.0;
        if (dist > attackRange * 0.7) { along = 1.5 + Random.Value() * 2.0; }
        else if (dist < attackRange * 0.4) { along = -(2.0 + Random.Value() * 2.0); }
        repoPoint = Vector3{pos.X + nx * along - nz * side * lateral, pos.Y, pos.Z + nz * along + nx * side * lateral};
        repoLeft = 2.5;
    }

    // run to the hiding spot, wait there (the magazine refills meanwhile), then go back to find the target
    private void TickCover(float dt, Vector3 pos, Vector3 teye, bool hasTarget) {
        float dx = coverPoint.X - pos.X;
        float dz = coverPoint.Z - pos.Z;
        float len = Math.Sqrt(dx * dx + dz * dz);
        coverGiveUp -= dt;
        if (len > 0.5 && coverGiveUp > 0.0) {
            WalkTo(pos, coverPoint, runSpeed, dt, 0.5);
            return;
        }
        // hiding: stand still, reload
        if (ammo < magazineSize && reloadLeft <= 0.0) { reloadLeft = reloadTime; }
        hideLeft -= dt;
        if (hideLeft <= 0.0 && reloadLeft <= 0.0) {
            coverCooldown = 5.0;
            if (hasTarget) { state = EnemyState.Chase; } else { state = EnemyState.Patrol; }
        }
    }

    // ── shooting ─────────────────────────────────────────────────────────────
    private void TickTimers(float dt) {
        if (shotTimer > 0.0) { shotTimer -= dt; }
        if (pauseLeft > 0.0) { pauseLeft -= dt; }
        if (reactLeft > 0.0) { reactLeft -= dt; }
        if (firedAnim > 0.0) { firedAnim -= dt; }
        if (coverCooldown > 0.0) { coverCooldown -= dt; }
        if (reloadLeft > 0.0) {
            reloadLeft -= dt;
            if (reloadLeft <= 0.0) { ammo = magazineSize; }
        }
    }

    private void TryShoot(Vector3 eye) {
        if (!aimValid || reloadLeft > 0.0 || reactLeft > 0.0 || pauseLeft > 0.0 || shotTimer > 0.0) { return; }
        // never fire at something it is not facing (no shooting sideways or backwards)
        float yawToAim = YawToward(aimPoint.X - eye.X, aimPoint.Z - eye.Z);
        if (Math.Abs(Mathf.NormalizeAngle(yawToAim - transform.Rotation.Y)) > 20.0) { return; }
        if (ammo <= 0) { reloadLeft = reloadTime; return; }
        FireShot(eye);
        ammo = ammo - 1;
        shotTimer = 1.0 / rof;
        firedAnim = 0.25;
        burstLeft = burstLeft - 1;
        if (burstLeft <= 0) {
            burstLeft = burstShots;
            pauseLeft = attackCooldown * (0.7 + 0.6 * Random.Value());
        }
    }

    // the aim point trails the target; a newly seen target is first aimed at a little beside it
    private void TrackAim(float dt, Vector3 teye) {
        if (!aimValid) {
            aimValid = true;
            aimTime = 0.0;
            float e = aimStartError;
            aimPoint = teye + Vector3{(Random.Value() - 0.5) * 2.0 * e, (Random.Value() - 0.5) * e, (Random.Value() - 0.5) * 2.0 * e};
            reactLeft = Math.Max(reactLeft, reactionTime * (0.8 + 0.6 * Random.Value()));
        }
        float k = 1.0 - Math.Pow(0.5, dt * aimTrackRate);
        aimPoint = aimPoint + (teye - aimPoint) * k;
        aimTime += dt;
    }

    // one bullet: the aim point plus a scatter that is wider when the aim has not settled, the shooter moves, the target is far or the burst is long
    private void FireShot(Vector3 eye) {
        if (shots == null) {
            Node3D beam = Scene.Find("BulletBeam");
            if (beam != null) { shots = beam.GetComponent<Bullet>(); }
            if (shots == null) { return; }
        }
        Vector3 toAim = aimPoint - eye;
        float dist = toAim.Length();
        Vector3 dir = toAim.Normalize();
        float settle = Math.Clamp(aimTime / aimSettleTime, 0.0, 1.0);
        float deg = aimSpreadDeg * (1.0 + (1.0 - settle) * 1.5);
        deg = deg * (1.0 + dist / Math.Max(attackRange, 1.0) * 0.4);
        if (animSpeed > 0.8) { deg = deg * 1.6; }
        deg = deg + (burstShots - burstLeft) * 0.4;
        float sp = deg * 0.0174533;
        float nx = Random.Value() + Random.Value() - 1.0;      // triangular noise: mostly near the aim point, sometimes wide
        float ny = Random.Value() + Random.Value() - 1.0;
        float nz = Random.Value() + Random.Value() - 1.0;
        Vector3 shot = Vector3{dir.X + nx * sp, dir.Y + ny * sp * 0.6, dir.Z + nz * sp};
        shot = shot.Normalize();
        Vector3 from = eye;
        if (muzzle != null) { from = muzzle.WorldPosition; }
        Audio.PlayAt(muzzleSound, eye, 60.0, muzzleVolume, 1.0, 0.03);
        shots.Hitscan(me, from, eye, shot, weaponRange, attackDamage, headshotMult);
    }

    // ── sight and cover ──────────────────────────────────────────────────────
    // nothing of the world between the two points (characters never block: they are not on the world layer)
    private bool CanSee(Vector3 from, Vector3 to) {
        Vector3 d = to - from;
        float len = d.Length();
        if (len < 0.1) { return true; }
        if (Physics.Raycast(from, d * (1.0 / len), len, worldMask, me)) {
            Node3D hit = Physics.HitNode();
            blocker = "?";
            if (hit != null) { blocker = hit.Name; }
            return false;
        }
        return true;
    }

    private bool WantsCover() {
        if (coverCooldown > 0.0) { return false; }
        if (ammo <= 0) { return true; }
        return coverHealth > 0.0 && body.Health < maxHp * coverHealth;
    }

    // the nearest spot around this bot (two rings, twelve directions) that is reachable in a straight line and hidden from the threat's eyes
    private bool FindCover(Vector3 pos, Vector3 threatEye) {
        Vector3 myEye = pos + Vector3{0.0, eyeHeight, 0.0};
        bool found = false;
        float bestR = 1000000.0;
        for (int ring = 0; ring < 2; ring++) {
            float r = coverRadius * (0.5 + 0.5 * ring);
            for (int k = 0; k < 12; k++) {
                float a = k * (Mathf.TwoPi / 12.0);
                Vector3 c = Vector3{pos.X + Math.Cos(a) * r, pos.Y, pos.Z + Math.Sin(a) * r};
                Vector3 cEye = c + Vector3{0.0, eyeHeight, 0.0};
                if (!CanSee(myEye, cEye)) { continue; }              // a wall on the way
                if (CanSee(threatEye, cEye)) { continue; }           // still in the threat's sight
                if (r < bestR) {
                    bestR = r;
                    coverPoint = c;
                    found = true;
                }
            }
            if (found) { return true; }
        }
        return false;
    }

    private float DistanceXZ(Vector3 a, Vector3 b) {
        float dx = a.X - b.X;
        float dz = a.Z - b.Z;
        return Math.Sqrt(dx * dx + dz * dz);
    }

    // a hostile was noticed: the alert voice, a short reaction delay, then the fight
    private void OnSpotted() {
        state = EnemyState.Chase;
        reactLeft = reactionTime;
        if (voiceCooldown <= 0.0 && group == "enemy") {
            Audio.DuckMusic(0.2, 0.2);
            duckTimer = 3.0;
            Say("voice/enemy_alert.wav", 1.0, 25.0, 0.0);
            voiceCooldown = 5.0;
        }
    }

    // ── movement ─────────────────────────────────────────────────────────────
    // What the engine did with Velocity last step (slide + gravity): a wall costs speed. Read BEFORE this step's smoothing.
    private void ReadBody() {
        grounded = body.IsOnFloor();
        Vector3 real = body.GetRealVelocity();
        velX = real.X;
        velZ = real.Z;
        if (velX * velX + velZ * velZ < 0.0004) {
            velX = 0.0;
            velZ = 0.0;
        }
        // what the animation follows: the speed and heading the body REALLY has (a bot pushing against a wall does not walk on the spot)
        float moved = Math.Sqrt(velX * velX + velZ * velZ);
        animSpeed += (moved - animSpeed) * 0.25;
    }

    // This script never moves the body: it writes the horizontal part of Velocity, the engine does gravity and the move.
    private void TickBody(float dt) {
        body.Velocity = Vector3{velX, body.Velocity.Y, velZ};
        body.PushOut();
    }

    private void TickFootsteps(float dt) {
        if (velX * velX + velZ * velZ <= 0.04) {
            stepTimer = 0.0;
            return;
        }
        float interval = 0.5;
        if (velX * velX + velZ * velZ > 9.0) { interval = 0.32; }
        stepTimer += dt;
        if (stepTimer >= interval) {
            stepTimer = 0.0;
            Say("sounds/footstep_dirt.wav", 0.55, 20.0, 0.08);
        }
    }

    // the same locomotion states as the player; the body only ever moves the way it faces, so the forward clips are always right
    private void TickAnimation() {
        AnimStates.Locomotion(me, animSpeed, grounded, firedAnim > 0.0, false, 0.0);
    }

    // ── facing ───────────────────────────────────────────────────────────────
    private float YawToward(float vx, float vz) { return Math.ToDegrees(Math.Atan2(vx, vz)); }

    // turns the body toward `wantYaw` by at most turnSpeed * dt degrees; returns the angle still left to turn (degrees, signed)
    private float TurnTo(float wantYaw, float dt) {
        Vector3 rot = transform.Rotation;
        float diff = Mathf.NormalizeAngle(wantYaw - rot.Y);
        float step = turnSpeed * dt;
        if (Math.Abs(diff) <= step) { step = diff; }
        else if (diff < 0.0) { step = -step; }
        transform.Rotation = Vector3{rot.X, rot.Y + step, rot.Z};
        return diff - step;
    }

    // walks toward `goal`: turns first, and the speed follows how well the body faces it (nothing moves sideways); true on arrival
    private bool WalkTo(Vector3 pos, Vector3 goal, float speed, float dt, float stopDist) {
        float dx = goal.X - pos.X;
        float dz = goal.Z - pos.Z;
        float len = Math.Sqrt(dx * dx + dz * dz);
        if (len <= stopDist) { return true; }
        float left = TurnTo(YawToward(dx, dz), dt);
        float align = Math.Clamp(1.0 - Math.Abs(left) / 60.0, 0.0, 1.0);     // 60 degrees or more off: turn on the spot
        float yaw = transform.Rotation.Y * 0.0174533;
        wantX = Math.Sin(yaw) * speed * align;
        wantZ = Math.Cos(yaw) * speed * align;
        return false;
    }

    // ── targets, damage, death ───────────────────────────────────────────────
    // the nearest living, visible character that is hostile to this one (the player or another AI)
    Character3D PickTarget() {
        Character3D best = null;
        float bestD2 = 1000000000000.0;
        Vector3 pos = transform.Position;
        int n = Scene.NodeCount();
        int i = 0;
        while (i < n) {
            Node3D other = Scene.NodeAt(i);
            i++;
            if (other == null || other == me) { continue; }
            Character3D c = other.GetComponent<Character3D>();
            if (c == null || c.IsDead || !c.Visible) { continue; }
            if (!c.IsPlayer && !c.IsAI) { continue; }
            if (!Hostile(c)) { continue; }
            Vector3 op = c.Transform.Position;
            float dx = op.X - pos.X;
            float dz = op.Z - pos.Z;
            float d2 = dx * dx + dz * dz;
            if (d2 < bestD2) {
                bestD2 = d2;
                best = c;
            }
        }
        return best;
    }

    // team 0 = "no team" fights everybody
    private bool Hostile(Character3D c) {
        if (body.Team == 0 || c.Team == 0) { return true; }
        return body.Team != c.Team;
    }

    // ── this enemy's combat: Bullet.gs / other bots call TakeDamage; everything that REACTS is a named handler in this file ───
    // a bullet or a blow: it goes through the armor first (a body hit meets the vest, a headshot the helmet), the rest is TakeDamage
    public void TakeHit(Node3D attacker, int damage, bool head) {
        if (state == EnemyState.Dead) { return; }
        TakeDamage(attacker, armor.Absorb(damage, head));
    }

    public ArmorSet Armor() { return armor; }

    // damage straight to the health (fire, the debug kill): no armor
    public void TakeDamage(Node3D attacker, int damage) {
        if (state == EnemyState.Dead) { return; }
        int left = body.Health - damage;
        if (left < 0) { left = 0; }
        body.Health = left;

        OnEnemyHit(attacker, damage);
        if (left <= 0) { OnEnemyDeath(attacker); }
    }

    private void OnEnemySpawned() {
        AnimStates.Locomotion(me, 0.0, true, false, false, 0.0);
    }

    // this enemy was hit: the hurt voice
    private void OnEnemyHit(Node3D attacker, int damage) {
        if (state == EnemyState.Patrol && attacker != null) { OnSpotted(); }       // shot from out of sight: it comes looking
        aimTime = Math.Max(0.0, aimTime - 0.6);                                       // a hit throws the aim off
        Say("voice/enemy_hurt.wav", 0.9, 15.0, 0.0);
    }

    // this enemy's health reached zero (`killer` may be null); a kill by the local player counts for the match
    private void OnEnemyDeath(Node3D killer) {
        state = EnemyState.Dead;
        string by = "nobody";
        if (killer != null) { by = killer.Name; }
        Debug.Log($"[Kill] {myName} eliminated by {by}");
        aimValid = false;
        respawnLeft = respawnDelay;
        body.Velocity = Vector3{0.0, body.Velocity.Y, 0.0};     // stop sliding; gravity stays the engine's
        body.Visible = false;
        Colliders.Set(me, false);
        Say("voice/enemy_death.wav", 1.0, 18.0, 0.0);
        if (killer != null) {
            Character3D kc = killer.GetComponent<Character3D>();
            if (kc != null && kc.IsPlayer) {
                Session.Kills++;
                Inventory.AddCoins(Inventory.KillReward);
                Feedback.Kill(myName, Inventory.KillReward);
            }
        }
    }

    // eliminated: after respawnDelay seconds it comes back at its spawn point with full health, fresh armor and a full magazine
    private void TickRespawn(float dt) {
        respawnLeft -= dt;
        if (respawnLeft > 0.0) { return; }
        body.Teleport(spawnPoint);
        body.Health = maxHp;
        armor = ArmorSet.For(Match.CharacterOf(me), Match.ParticipantOf(me));
        Colliders.Set(me, true);
        body.Visible = true;
        velX = 0.0;
        velZ = 0.0;
        animSpeed = 0.0;
        ammo = magazineSize;
        reloadLeft = 0.0;
        burstLeft = burstShots;
        pauseLeft = 0.0;
        reactLeft = 0.0;
        aimValid = false;
        repoLeft = 0.0;
        idleLeft = 0.0;
        coverCooldown = 0.0;
        patrolCenter = spawnPoint;
        patrolTarget = spawnPoint;
        state = EnemyState.Patrol;
        OnEnemySpawned();
    }

    // One of this character's sounds, heard at its position (file, volume, audible range in metres, random pitch variance)
    private void Say(string file, float volume, float range, float variance) {
        if (group != "enemy") { return; }
        Audio.PlayAt(file, transform.Position, range, volume, 1.0, variance);
    }
}
