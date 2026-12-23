// world/Layers.h  --  physics layers: which colliders interact.
//
// Every collider is ON one layer (alpha:layer) and COLLIDES WITH a set of layers (alpha:mask). Two colliders interact only when each
// one's mask has the other's layer. A layer is a number 0..31 or one of the names below; a mask is a comma list of those ("default,hitbox")
// or "all" / "none".
//
//   default    0  the world: static geometry, Collision3D / StaticBody3D / MeshCollider3D
//   character  1  a character's ONE root capsule: what the world, walls and floors stop (CharacterBody)
//   hitbox     2  the head / body colliders on a character's bones: ONLY for bullets and damage, they never stop a body
//   projectile 3  bullets
//   head       4  the hit-box on a character's head bone: like hitbox, but a bullet that touches it is a HEADSHOT (Bullet.gs reads the layer, not a
//                 name - a cloned prefab's children are renamed "HeadCollider(Clone)")
//
// <Character3D> ... <CapsuleCollider3D alpha:layer="character" alpha:mask="default"/>      the body: collides with the world only
//                   <SphereCollider3D  alpha:layer="hitbox"    alpha:mask="projectile" alpha:trigger="true"/>   a bone's head hitbox
#pragma once
#include <string>
#include <strings.h>

namespace TDWorld {

constexpr int kLayerDefault = 0, kLayerCharacter = 1, kLayerHitbox = 2, kLayerProjectile = 3, kLayerHead = 4;

// "hitbox" / "2" -> 2. False (and `out` untouched) for anything else.
inline bool parseLayer(const std::string& s, int& out) {
    static const struct { const char* n; int v; } names[] = { {"default", kLayerDefault}, {"character", kLayerCharacter}, {"hitbox", kLayerHitbox}, {"projectile", kLayerProjectile}, {"head", kLayerHead} };
    size_t b = s.find_first_not_of(" \t"), e = s.find_last_not_of(" \t");
    if (b == std::string::npos) return false;
    const std::string t = s.substr(b, e - b + 1);
    for (const auto& n : names) if (strcasecmp(t.c_str(), n.n) == 0) { out = n.v; return true; }
    if (t.size() > 2) return false;
    int v = 0;
    for (char ch : t) { if (ch < '0' || ch > '9') return false; v = v * 10 + (ch - '0'); }
    if (v > 31) return false;
    out = v; return true;
}

// "default,hitbox" -> bit mask. "all" = every layer, "none" = no layer. False (and `out` untouched) if any item is not a layer.
inline bool parseLayerMask(const std::string& s, int& out) {
    if (strcasecmp(s.c_str(), "all") == 0)  { out = -1; return true; }
    if (strcasecmp(s.c_str(), "none") == 0) { out = 0;  return true; }
    unsigned m = 0; size_t i = 0;
    while (i <= s.size()) {
        size_t j = s.find(',', i); if (j == std::string::npos) j = s.size();
        int l; if (!parseLayer(s.substr(i, j - i), l)) return false;
        m |= 1u << l; i = j + 1;
    }
    out = (int)m; return true;
}

}  // namespace TDWorld
