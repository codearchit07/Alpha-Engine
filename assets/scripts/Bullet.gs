package AlphaGame;

import AlphaEngine;

// =============================================================================
// Bullet.gs - HITSCAN shooting. A shot is one ray, not a projectile: it hits what it reaches the moment the trigger fires.
//
// Attached to the "BulletBeam" Line3D node in World_Scene.xml (no bullet model, no projectile):
//   Hitscan(...) is a single Physics.Raycast along the camera ray. The shooter (and every collider below it: its bone hit-boxes, weapon,
//   camera) is ignored; the layer mask lets the ray meet the world and the characters' hit-boxes (body / head) but not their root capsule.
//   What the ray hits first ends the shot. A living enemy takes the damage (a hit on the head hit-box = headshot: damage times the
//   weapon's HeadshotMult); a friend or a wall just stops the ray.
//   The BEAM is the picture of the shot: a Line3D from the weapon's Muzzle node to the point the ray ended (what the camera aimed at),
//   shown for a split second and thinning out as it fades.
//
// Shooting (Weapon.gs):
//     Bullet shots = Scene.Find("BulletBeam").GetComponent<Bullet>();
//     shots.Hitscan(shooter, muzzlePosition, origin, direction, range, damage, headshotMult);
// =============================================================================

public class Bullet : NodeScript {
    [Export("damage.minDamage")]    private int   minDamage = 1;
    [Export("beam.life")]           private float beamLife = 0.07;        // seconds a beam stays visible
    [Export("beam.startWidth")]     private float beamStartWidth = 0.035; // metres at the muzzle ...
    [Export("beam.endWidth")]       private float beamEndWidth = 0.012;   // ... and at the far end
    // the physics layers a shot can meet (world/Layers.h): default 0 (the world) + hitbox 2 (body) + head 4. Bit i = layer i: 1 + 4 + 16.
    private int hitMask = 21;
    private int headLayer = 4;                    // the physics layer of a character's head hit-box
    // the particle burst on a registered hit: the preset assets/Particles/<name>.toml (leave empty for none)
    [Export("hit.effect")]          private string hitEffect = "hit_leaf";      // the leaves ...
    [Export("hit.effect2")]         private string hitEffect2 = "hit_blood";     // ... and the green blood, together
    [Export("hit.effect3")]         private string hitEffect3 = "hit_spark";     // ... plus a flash of sparks right on the target

    private Line3D beam;
    private float beamTimer = 0.0;

    public void Awake() {
        beam = GetComponent<Line3D>();
        if (beam != null) { beam.Visible = false; }
    }

    // the beam thins out and disappears
    public void Update(float dt) {
        if (beam == null || beamTimer <= 0.0) { return; }
        beamTimer -= dt;
        if (beamTimer <= 0.0) { beam.Visible = false; return; }
        float k = beamTimer / beamLife;
        beam.StartWidth = beamStartWidth * k;
        beam.EndWidth = beamEndWidth * k;
    }

    // `muzzle` = where the beam starts (the weapon's Muzzle node); `origin` / `direction` = the camera ray the shot is fired along
    public void Hitscan(Node3D shooter, Vector3 muzzle, Vector3 origin, Vector3 direction, float range, int baseDamage, float headshotMult) {
        Vector3 dir = direction.Normalize();
        float reached = range;                    // how far along the ray the shot got: where the beam ends
        if (Physics.Raycast(origin, dir, range, hitMask, shooter)) {
            reached = Physics.HitDistance();
            Node3D collider = Physics.HitNode();
            Vector3 point = Physics.HitPoint();                  // read now: the damage below may run other physics queries
            Vector3 normal = Physics.HitNormal();
            if (OnRayHit(shooter, collider, baseDamage, headshotMult)) { SpawnHitEffect(point, normal, dir); }
        }
        ShowBeam(muzzle, origin + dir * reached);
    }

    private void ShowBeam(Vector3 from, Vector3 to) {
        if (beam == null) { return; }
        beam.WorldSpace = true;
        beam.SetLine(from, to);
        beam.StartWidth = beamStartWidth;
        beam.EndWidth = beamEndWidth;
        beam.Visible = true;
        beamTimer = beamLife;
    }

    // ── helpers ──────────────────────────────────────────────────────────────
    // the ray met `collider`: if it belongs to a living enemy of the shooter, that enemy is hurt
    // returns true when the hit was REGISTERED (a living enemy took the damage)
    private bool OnRayHit(Node3D shooter, Node3D collider, int baseDamage, float headshotMult) {
        Node3D body = CharacterNodeOf(collider);
        if (body == null) { return false; }                    // a wall, a tree, the ground: the shot is spent
        Character3D target = body.GetComponent<Character3D>();
        if (target.Health <= 0 || !Hostile(shooter, target)) { return false; }
        Collision3D box = collider.GetComponent<Collision3D>();
        bool head = box != null && box.GetLayer() == headLayer;
        OnBulletHit(shooter, body, baseDamage, headshotMult, head);
        return true;
    }

    // the hit leaves: a burst at the point the ray met the hit-box, thrown out along the surface normal and back toward the shooter
    private void SpawnHitEffect(Vector3 point, Vector3 normal, Vector3 shotDir) {
        Vector3 back = shotDir * -1.0;
        Vector3 outward = back;
        if (normal.Length() > 0.01) {
            Vector3 mixed = normal.Normalize() + back;
            if (mixed.Length() > 0.01) { outward = mixed.Normalize(); }
        }
        // sideways and back, never up: a hit-box normal on a head / shoulder points up and the leaves flew over the target
        Vector3 low = Vector3{outward.X, outward.Y * 0.2, outward.Z};
        if (low.Length() > 0.01) { outward = low.Normalize(); }
        if (hitEffect != "") { Particles.Burst(hitEffect, point, outward); }
        if (hitEffect2 != "") { Particles.Burst(hitEffect2, point, outward); }
        if (hitEffect3 != "") { Particles.Burst(hitEffect3, point, outward); }
    }

    // the node of the character a collider belongs to: the node itself, or the node a collider on one of its bones hangs below
    private Node3D CharacterNodeOf(Node3D n) {
        int depth = 0;
        while (n != null && depth < 16) {
            if (n.GetComponent<Character3D>() != null) { return n; }
            n = n.Parent();
            depth++;
        }
        return null;
    }

    // the damage goes to the target's own script (Enemy.TakeDamage / PlayerMover.TakeDamage: health, hurt voice, death, the kill count)
    private void OnBulletHit(Node3D shooter, Node3D target, int baseDamage, float headshotMult, bool head) {
        int dmg = baseDamage;
        if (head) { dmg = (int)(baseDamage * headshotMult + 0.5); }
        if (dmg < minDamage) { dmg = minDamage; }

        Character3D tc0 = target.GetComponent<Character3D>();
        bool handled = false;
        if (tc0 != null && tc0.IsPlayer) {                      // the local player: decided by the character, not by guessing a script
            PlayerMover player = target.GetComponent<PlayerMover>();
            if (player != null) { player.TakeHit(shooter, dmg, head); handled = true; }
        } else {
            Enemy enemy = target.GetComponent<Enemy>();
            if (enemy != null) { enemy.TakeHit(shooter, dmg, head); handled = true; }
        }
        if (!handled) { Debug.Warn("Bullet: hit '" + target.Name + "' but it has no PlayerMover / Enemy script: no damage dealt"); }
        // the hit marker: only for the local player's own bullets
        if (shooter != null) {
            Character3D sc = shooter.GetComponent<Character3D>();
            Character3D tc = target.GetComponent<Character3D>();
            if (sc != null && sc.IsPlayer && tc != null) { Feedback.Hit(head, tc.Health <= 0); }
        }
    }

    // is `other` an enemy of the shooter? (the team rule itself: Roles.Hostile)
    private bool Hostile(Node3D shooter, Character3D other) {
        if (shooter == null) { return true; }
        Character3D mine = shooter.GetComponent<Character3D>();
        if (mine == null) { return true; }
        return Roles.Hostile(mine.Team, other.Team);
    }
}
