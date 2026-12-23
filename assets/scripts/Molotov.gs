package AlphaGame;

import AlphaEngine;

// =============================================================================
// Molotov.gs - the throwable. A script on the "BulletBeam" node (next to Bullet.gs); PlayerMover.gs calls Throw when the throwable slot of the
// backpack is tapped (Backpack.gs -> Inventory.ThrowQueued).
//
//   * the BOTTLE flies a ballistic arc (gravity, no engine rigid body): each fixed step it moves along its velocity and a Physics.Raycast over
//     that step decides whether it hit the world or a character. It is drawn as a spinning particle sprite ("molotov_bottle" preset).
//   * on impact it breaks: a splash of green flame, and the ground there burns for fireSeconds - a pool of green flames
//     (the "fire_green" preset, emitted every fireStep seconds at random points of the pool) that hurts every enemy standing in it.
// All the numbers are [Export]s; the look of the flames is assets/Particles/fire_green.toml.
// =============================================================================
public class Molotov : NodeScript {
    [Export("molotov.speed")]       private float throwSpeed = 15.0;      // m/s of the throw
    [Export("molotov.lift")]        private float lift = 0.22;            // extra upward share of the aim direction: a lob, not a laser
    [Export("molotov.gravity")]     private float gravity = 12.0;         // m/s^2
    [Export("molotov.fireRadius")]  private float fireRadius = 3.2;       // metres: the burning pool
    [Export("molotov.fireSeconds")] private float fireSeconds = 7.0;
    [Export("molotov.burnDamage")]  private int burnDamage = 8;           // per burn tick, to every enemy in the pool
    [Export("molotov.burnTick")]    private float burnTick = 0.5;         // seconds between burn ticks
    [Export("molotov.fireStep")]    private float fireStep = 0.07;        // seconds between flame bursts
    [Export("molotov.maxFlight")]   private float maxFlight = 6.0;        // seconds: a bottle that never lands is dropped

    private int hitMask = 3;                                              // layers 0 (the world) and 1 (characters)

    // the bottle in flight
    private bool flying = false;
    private Vector3 pos = Vector3{};
    private Vector3 vel = Vector3{};
    private float flightTime = 0.0;
    private Node3D thrower = null;

    // the burning pools (at most 3 at once): centre, seconds left, and the two timers
    private float[] fx = new float[3];
    private float[] fy = new float[3];
    private float[] fz = new float[3];
    private float[] fLeft = new float[3];
    private float[] fEmit = new float[3];
    private float[] fBurn = new float[3];

    public void Throw(Vector3 origin, Vector3 aim, Node3D by) {
        Vector3 d = aim.Normalize();
        Vector3 lobbed = Vector3{d.X, d.Y + lift, d.Z};
        d = lobbed.Normalize();
        pos = origin;
        vel = d * throwSpeed;
        flightTime = 0.0;
        thrower = by;
        flying = true;
    }

    public void FixedUpdate(float dt) {
        if (flying) { StepBottle(dt); }
        for (int i = 0; i < 3; i++) {
            if (fLeft[i] > 0.0) { StepFire(i, dt); }
        }
    }

    private void StepBottle(float dt) {
        flightTime += dt;
        vel = Vector3{vel.X, vel.Y - gravity * dt, vel.Z};
        Vector3 step = Vector3{vel.X * dt, vel.Y * dt, vel.Z * dt};     // this step's movement
        float len = step.Length();
        if (len > 0.0001 && Physics.Raycast(pos, step.Normalize(), len, hitMask, thrower)) {
            Break(Physics.HitPoint());
            return;
        }
        pos = pos + step;
        Particles.Burst("molotov_bottle", pos, Vector3{0.0, 1.0, 0.0});
        if (flightTime > maxFlight) { flying = false; }
    }

    // the bottle breaks at `at`: the fire sits on the ground below that point
    private void Break(Vector3 at) {
        flying = false;
        Vector3 ground = at;
        if (Physics.Raycast(Vector3{at.X, at.Y + 0.6, at.Z}, Vector3{0.0, -1.0, 0.0}, 5.0, 1, thrower)) {
            ground = Physics.HitPoint();
        }
        ground = Vector3{ground.X, ground.Y + 0.05, ground.Z};
        Particles.Burst("molotov_splash", ground, Vector3{0.0, 1.0, 0.0});

        int slot = 0;                                                      // a free pool, else the one closest to going out
        float least = 1000000.0;
        for (int i = 0; i < 3; i++) {
            if (fLeft[i] <= 0.0) { slot = i; break; }
            if (fLeft[i] < least) { least = fLeft[i]; slot = i; }
        }
        fx[slot] = ground.X;
        fy[slot] = ground.Y;
        fz[slot] = ground.Z;
        fLeft[slot] = fireSeconds;
        fEmit[slot] = 0.0;
        fBurn[slot] = 0.0;
    }

    private void StepFire(int i, float dt) {
        fLeft[i] -= dt;
        // flames: a few random points of the pool every fireStep seconds
        fEmit[i] += dt;
        while (fEmit[i] >= fireStep) {
            fEmit[i] -= fireStep;
            for (int k = 0; k < 3; k++) {
                float r = fireRadius * Math.Sqrt(Random.Value());
                float a = Random.Value() * Mathf.TwoPi;
                Particles.Burst("fire_green", Vector3{fx[i] + r * Math.Cos(a), fy[i], fz[i] + r * Math.Sin(a)}, Vector3{0.0, 1.0, 0.0});
            }
        }
        // burning: every burnTick seconds each enemy inside the pool takes damage
        fBurn[i] += dt;
        if (fBurn[i] >= burnTick) {
            fBurn[i] -= burnTick;
            Burn(i);
        }
    }

    private void Burn(int i) {
        for (Node3D e in Roles.Enemies()) {
            if (e == null) { continue; }
            Vector3 p = e.WorldPosition;
            float dx = p.X - fx[i];
            float dz = p.Z - fz[i];
            if (dx * dx + dz * dz > fireRadius * fireRadius) { continue; }
            if (Math.Abs(p.Y - fy[i]) > 3.0) { continue; }
            Enemy enemy = e.GetComponent<Enemy>();
            if (enemy != null) { enemy.TakeDamage(thrower, burnDamage); }
        }
    }
}
