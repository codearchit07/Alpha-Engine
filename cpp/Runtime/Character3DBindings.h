#pragma once
// Runtime/Character3DBindings.h - `Character3D : Collision3D` (declaration: assets/api/Character3D.gs).
// Character DATA and the engine's character movement. Damage rules, AI and game rules are scripts.
#include "world/World.h"
#include "Vector3Bindings.h"
namespace Character3DBindings {
    // ---- data ----
    int   GetHealth  (Character3D* self);   void SetHealth(Character3D* self, int hp);
    int   GetTeam    (Character3D* self);   void SetTeam  (Character3D* self, int team);
    float GetHeight  (Character3D* self);
    float GetRadius  (Character3D* self);
    float GetStepOffset(Character3D* self);
    void  SetStepOffset(Character3D* self, float v);
    bool  GetIsDead  (Character3D* self);
    bool  GetIsPlayer(Character3D* self);
    bool  GetIsAI    (Character3D* self);
    bool  GetIsGrounded(Character3D* self); void SetIsGrounded(Character3D* self, bool grounded);

    // ---- movement (world/CharacterBody.cpp) ----
    bool  MoveAndSlide (Character3D* self, const SVec3& velocity);
    TDWorld::CollisionInfo* MoveAndCollide(Character3D* self, const SVec3& motion);
    void  Teleport     (Character3D* self, const SVec3& position);
    bool  Jump         (Character3D* self, float force);
    bool  IsOnFloor    (Character3D* self);
    bool  PushOut        (Character3D* self);                              // pushes the capsule out of mesh geometry and colliders; true if it was embedded
    bool  IsOverlapping  (Character3D* self);                              // embedded in solid geometry right now (plain contact does not count)
    bool  Unstick        (Character3D* self, float maxDist);               // moves an embedded character to the nearest free pose; true if it moved
    float GroundDistance (Character3D* self, float maxDist, float stepUp);  // feet to the nearest support: >0 above, 0 on it, <0 a step up; 1e9 = none
    float HeadClearance  (Character3D* self, float maxDist);               // free space above the head, capped at maxDist
    bool  IsOnWall     (Character3D* self);
    bool  IsOnCeiling  (Character3D* self);
    SVec3 GetFloorNormal(Character3D* self);
    SVec3 GetLastMotion (Character3D* self);
    SVec3 GetRealVelocity(Character3D* self);
    int   GetSlideCollisionCount(Character3D* self);
    TDWorld::CollisionInfo* GetSlideCollision(Character3D* self, int index);
}
