// Runtime/Character3DBindings.cpp - see Character3DBindings.h
#include "Character3DBindings.h"

namespace {
TDWorld::Vector3 tv(const SVec3& v) { return TDWorld::Vector3(v.x, v.y, v.z); }
}

namespace Character3DBindings {

// ---- data ----
int   GetHealth(Character3D* s)  { return s ? s->hp : 0; }
void  SetHealth(Character3D* s, int hp) { if (s) s->hp = hp; }
int   GetTeam(Character3D* s)    { return s ? s->team : 0; }
void  SetTeam(Character3D* s, int t)    { if (s) s->team = t; }
float GetHeight(Character3D* s)  { return s ? s->height : 0.f; }
float GetRadius(Character3D* s)  { return s ? s->radius : 0.f; }
float GetStepOffset(Character3D* s) { return s ? s->stepOffset : 0.f; }
void  SetStepOffset(Character3D* s, float v) { if (s) s->stepOffset = v < 0.f ? 0.f : v; }
bool  GetIsDead(Character3D* s)  { return !s || s->hp <= 0; }
bool  GetIsPlayer(Character3D* s){ return s && s->IsLocalPlayer(); }
bool  GetIsAI(Character3D* s)    { return s && s->IsAI(); }
bool  GetIsGrounded(Character3D* s) { return s && s->body.isGrounded; }
void  SetIsGrounded(Character3D* s, bool g) { if (s) s->body.isGrounded = g; }

// ---- movement ----
bool  MoveAndSlide(Character3D* c, const SVec3& v)        { if (c) c->manualMove = true; return TDWorld::charMoveAndSlide(c, tv(v)); }
TDWorld::CollisionInfo* MoveAndCollide(Character3D* c, const SVec3& m) { return TDWorld::charMoveAndCollide(c, tv(m)); }
void  Teleport(Character3D* c, const SVec3& p)             { TDWorld::charTeleport(c, tv(p)); }
bool  Jump(Character3D* c, float f)                       { return TDWorld::charJump(c, f); }
bool  IsOnFloor  (Character3D* c)                         { return c && c->onFloor; }
bool  PushOut(Character3D* c)                           { return c && TDWorld::charDepenetrate(c); }
bool  IsOverlapping(Character3D* c)                        { return c && TDWorld::capsuleOverlapsAt(c, c->transform.position.x, c->transform.position.y, c->transform.position.z); }
bool  Unstick(Character3D* c, float maxDist)               { return c && TDWorld::unstickNode(c, maxDist); }
float GroundDistance(Character3D* c, float maxDist, float stepUp) { return c ? TDWorld::groundProbe(c, maxDist, stepUp) : 1e9f; }
float HeadClearance(Character3D* c, float maxDist)         { return c ? TDWorld::headClearance(c, maxDist) : 0.f; }
bool  IsOnWall   (Character3D* c)                         { return c && c->onWall; }
bool  IsOnCeiling(Character3D* c)                         { return c && c->onCeiling; }
SVec3 GetFloorNormal(Character3D* c)                      { return c ? SVec3(c->floorNormal) : SVec3(0, 1, 0); }
SVec3 GetLastMotion (Character3D* c)                      { return c ? SVec3(c->lastMotion) : SVec3(); }
SVec3 GetRealVelocity(Character3D* c)                     { return c ? SVec3(c->realVelocity) : SVec3(); }
int   GetSlideCollisionCount(Character3D* c)              { return c ? c->slideCount : 0; }
TDWorld::CollisionInfo* GetSlideCollision(Character3D* c, int i) { return (c && i >= 0 && i < c->slideCount) ? &c->slides[i] : nullptr; }


}  // namespace Character3DBindings
