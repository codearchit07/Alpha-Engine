package AlphaEngine;
// One contact. Handed to OnCollisionEnter / Stay / Exit and OnTriggerEnter / Stay / Exit, and returned by
// Character3D.MoveAndCollide / GetSlideCollision. Valid during the call that received it: copy what you need.
public native class CollisionInfo {
    // the other node involved (null: static world geometry with no node)
    public native Node3D GetNode();
    public native Vector3 GetContactPoint();
    // pointing away from the thing you touched
    public native Vector3 GetContactNormal();
    // this node's velocity minus the other node's
    public native Vector3 GetRelativeVelocity();
    public native float GetImpulse();
}
