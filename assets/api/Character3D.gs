package AlphaEngine;
// Character DATA + the engine's character movement. Damage rules and AI are scripts (lower Health yourself).
public native class Character3D : Collision3D {
    public native int Health { get; set; }
    public native int Team { get; set; }
    public native float Height { get; }
    public native float Radius { get; }
    public native float StepOffset { get; set; }   // highest step / door sill the capsule walks up (engine data player.stepUp)
    public native bool IsDead { get; }
    public native bool IsPlayer { get; }
    public native bool IsAI { get; }
    // written by the movement script after its own ground test, read by animation
    public native bool IsGrounded { get; set; }

    // ── movement (engine collision + sliding) ───────────────────────────────
    // Moves by velocity * dt (the fixed step inside OnMove / FixedUpdate, the frame time inside Update), sliding along
    // walls and floors. Returns true if it touched something. The engine already moves every character by its Velocity each fixed step (gravity included),
    // so only call this for a one-off manual move; it then skips the automatic move for that step.
    // Afterwards the Is* / Get* below describe what happened, and Velocity is what is left after sliding.
    public native bool MoveAndSlide(Vector3 velocity);
    // Moves by `motion` and STOPS at the first contact (no sliding). Returns that contact, or null if the way was clear.
    public native CollisionInfo MoveAndCollide(Vector3 motion);
    // Only from the floor: the next step moves up at least this fast. Returns true if it jumped.
    public native bool Jump(float force);
    // Respawn: puts the character at `position` and clears its velocity and floor state. Do not write transform.Position of a character in play.
    public native void Teleport(Vector3 position);
    public native bool IsOnFloor();
    public native bool PushOut();
    public native bool IsOverlapping();
    public native bool Unstick(float maxDist);
    public native float GroundDistance(float maxDist, float stepUp);
    public native float HeadClearance(float maxDist);
    public native bool IsOnWall();
    public native bool IsOnCeiling();
    public native Vector3 GetFloorNormal();
    // the displacement of the last move, and that divided by the time it took
    public native Vector3 GetLastMotion();
    public native Vector3 GetRealVelocity();
    // what the last move touched: the wall, floor, ceiling
    public native int GetSlideCollisionCount();
    public native CollisionInfo GetSlideCollision(int index);
}
