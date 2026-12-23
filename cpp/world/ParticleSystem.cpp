// world/ParticleSystem.cpp - the particle pool, burst spawning, the update step and the billboard geometry. See ParticleSystem.h.
// No GL in here (the draw call is world/ParticleDraw.cpp), so the simulation is testable on the host.
#include "world/ParticleSystem.h"
#include "foundation/MiniToml.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>

namespace TDWorld {
namespace ParticleSystem {
namespace {

std::mutex                                              gMutex;
std::map<std::string, std::unique_ptr<ParticleEmitter>> gPresets;     // stable addresses: a Particle points at its emitter
Particle                                                gPool[kMaxParticles];
int                                                     gLive = 0;
uint32_t                                                gRng = 2463534242u;
constexpr float kPi = 3.14159265f;

float rand01() {                                                      // xorshift32: plenty for visual scatter
    gRng ^= gRng << 13; gRng ^= gRng >> 17; gRng ^= gRng << 5;
    return (float)(gRng & 0xFFFFFFu) / 16777216.f;
}
float randRange(float a, float b) { return a + (b - a) * rand01(); }

void readColor(const mj::Value& root, const char* key, float out[3]) {
    const mj::Value* v = root.get(key);
    if (!v || !v->isArr() || v->a.size() < 3) return;
    for (int i = 0; i < 3; i++) out[i] = std::min(std::max((float)v->a[i].num(out[i]), 0.f), 1.f);
}

Vector3 normalized(float x, float y, float z, const Vector3& fallback) {
    const float l = sqrtf(x * x + y * y + z * z);
    return l > 1e-6f ? Vector3(x / l, y / l, z / l) : fallback;
}

void sanitize(ParticleEmitter& e) {                                   // a hand-edited toml must not be able to break the pool
    e.countMin = std::min(std::max(e.countMin, 0), 64);
    e.countMax = std::min(std::max(e.countMax, e.countMin), 64);
    e.lifeMin  = std::max(e.lifeMin, 0.05f);
    e.lifeMax  = std::max(e.lifeMax, e.lifeMin);
    e.scaleMin = std::max(e.scaleMin, 0.001f);
    e.scaleMax = std::max(e.scaleMax, e.scaleMin);
    e.scaleEnd = std::max(e.scaleEnd, 0.f);
    e.speedMax = std::max(e.speedMax, e.speedMin);
    e.spread   = std::min(std::max(e.spread, 0.f), 180.f);
    e.forward  = std::min(std::max(e.forward, 0.f), 1.f);
    e.drag     = std::max(e.drag, 0.f);
    e.spinMax  = std::max(e.spinMax, e.spinMin);
    e.radius   = std::max(e.radius, 0.f);
}

}  // namespace

bool definePreset(const std::string& name, const std::string& text, std::string& err) {
    mtoml::Result r;
    if (!mtoml::parse(text, r)) { err = r.err; return false; }
    auto e = std::make_unique<ParticleEmitter>();
    const mj::Value& v = r.root;
    e->name = name;
    e->material.texture   = mj::getStr(&v, "Texture", e->material.texture.c_str());
    e->material.additive  = mj::getBool(&v, "Additive", e->material.additive);
    e->material.depthTest = mj::getBool(&v, "DepthTest", e->material.depthTest);
    e->countMin   = mj::getInt(&v, "CountMin", e->countMin);
    e->countMax   = mj::getInt(&v, "CountMax", e->countMax);
    e->lifeMin    = (float)mj::getNum(&v, "LifeMin", e->lifeMin);
    e->lifeMax    = (float)mj::getNum(&v, "LifeMax", e->lifeMax);
    e->scaleMin   = (float)mj::getNum(&v, "ScaleMin", e->scaleMin);
    e->scaleMax   = (float)mj::getNum(&v, "ScaleMax", e->scaleMax);
    e->scaleEnd   = (float)mj::getNum(&v, "ScaleEnd", e->scaleEnd);
    e->speedMin   = (float)mj::getNum(&v, "SpeedMin", e->speedMin);
    e->speedMax   = (float)mj::getNum(&v, "SpeedMax", e->speedMax);
    e->spread     = (float)mj::getNum(&v, "Spread", e->spread);
    e->forward    = (float)mj::getNum(&v, "Forward", e->forward);
    e->gravity    = (float)mj::getNum(&v, "Gravity", e->gravity);
    e->drag       = (float)mj::getNum(&v, "Drag", e->drag);
    e->spinMin    = (float)mj::getNum(&v, "SpinMin", e->spinMin);
    e->spinMax    = (float)mj::getNum(&v, "SpinMax", e->spinMax);
    e->alphaStart = (float)mj::getNum(&v, "AlphaStart", e->alphaStart);
    e->alphaEnd   = (float)mj::getNum(&v, "AlphaEnd", e->alphaEnd);
    e->radius     = (float)mj::getNum(&v, "Radius", e->radius);
    readColor(v, "ColorA", e->colorA);
    readColor(v, "ColorB", e->colorB);
    sanitize(*e);
    std::lock_guard<std::mutex> g(gMutex);
    for (Particle& p : gPool) if (p.alive && p.emitter && p.emitter->name == name) { p.alive = false; gLive--; }   // a redefined preset: its old sprites go
    gPresets[name] = std::move(e);
    return true;
}

bool hasPreset(const std::string& name) {
    std::lock_guard<std::mutex> g(gMutex);
    return gPresets.count(name) != 0;
}

const ParticleEmitter* preset(const std::string& name) {
    std::lock_guard<std::mutex> g(gMutex);
    auto it = gPresets.find(name);
    return it == gPresets.end() ? nullptr : it->second.get();
}

int burst(const std::string& name, const Vector3& pos, const Vector3& dirIn) {
    std::lock_guard<std::mutex> g(gMutex);
    auto it = gPresets.find(name);
    if (it == gPresets.end()) return 0;
    const ParticleEmitter& e = *it->second;
    const Vector3 dir = normalized(dirIn.x, dirIn.y, dirIn.z, Vector3(0.f, 1.f, 0.f));
    // an orthonormal frame around the burst direction, to aim particles inside the cone
    const Vector3 helper = fabsf(dir.y) < 0.99f ? Vector3(0.f, 1.f, 0.f) : Vector3(1.f, 0.f, 0.f);
    const Vector3 t1 = normalized(helper.y * dir.z - helper.z * dir.y, helper.z * dir.x - helper.x * dir.z, helper.x * dir.y - helper.y * dir.x, Vector3(1.f, 0.f, 0.f));
    const Vector3 t2(dir.y * t1.z - dir.z * t1.y, dir.z * t1.x - dir.x * t1.z, dir.x * t1.y - dir.y * t1.x);
    const float cosMax = cosf(e.spread * kPi / 180.f);

    const int want = e.countMin + (int)(rand01() * (float)(e.countMax - e.countMin + 1));
    int spawned = 0, slot = 0;
    for (int n = 0; n < want; n++) {
        while (slot < kMaxParticles && gPool[slot].alive) slot++;
        if (slot >= kMaxParticles) break;                              // the pool is full: the rest of the burst is dropped
        Particle& p = gPool[slot];
        const float cz = cosMax + (1.f - cosMax) * rand01();           // uniform over the cone's solid angle
        const float sz = sqrtf(std::max(0.f, 1.f - cz * cz));
        const float ph = 2.f * kPi * rand01();
        const float cx = sz * cosf(ph), cy = sz * sinf(ph);
        const Vector3 d(t1.x * cx + t2.x * cy + dir.x * cz * e.forward, t1.y * cx + t2.y * cy + dir.y * cz * e.forward, t1.z * cx + t2.z * cy + dir.z * cz * e.forward);
        const float speed = randRange(e.speedMin, e.speedMax);
        const float jr = e.radius * cbrtf(rand01());                   // a point inside the start ball
        const Vector3 j = normalized(rand01() - 0.5f, rand01() - 0.5f, rand01() - 0.5f, Vector3(0.f, 1.f, 0.f));
        p = Particle();
        p.position = Vector3(pos.x + j.x * jr, pos.y + j.y * jr, pos.z + j.z * jr);
        p.velocity = Vector3(d.x * speed, d.y * speed, d.z * speed);
        p.acceleration = Vector3(0.f, -e.gravity, 0.f);
        p.rotation = rand01() * 2.f * kPi;
        p.angularVelocity = randRange(e.spinMin, e.spinMax) * kPi / 180.f;
        p.lifetime = randRange(e.lifeMin, e.lifeMax);
        p.scale = randRange(e.scaleMin, e.scaleMax);
        const float mix = rand01();
        for (int c = 0; c < 3; c++) p.color[c] = e.colorA[c] + (e.colorB[c] - e.colorA[c]) * mix;
        p.emitter = &e;
        p.alive = true;
        gLive++; spawned++;
    }
    return spawned;
}

void step(float dt) {
    if (!(dt > 0.f)) return;
    std::lock_guard<std::mutex> g(gMutex);
    if (gLive == 0) return;
    for (Particle& p : gPool) {
        if (!p.alive) continue;
        p.age += dt;
        if (p.age >= p.lifetime) { p.alive = false; gLive--; continue; }
        const float keep = std::max(0.f, 1.f - p.emitter->drag * dt);
        p.velocity.x = (p.velocity.x + p.acceleration.x * dt) * keep;
        p.velocity.y = (p.velocity.y + p.acceleration.y * dt) * keep;
        p.velocity.z = (p.velocity.z + p.acceleration.z * dt) * keep;
        p.position.x += p.velocity.x * dt;
        p.position.y += p.velocity.y * dt;
        p.position.z += p.velocity.z * dt;
        p.rotation += p.angularVelocity * dt;
    }
}

void build(const float* VP, const Vector3& camPos, std::vector<Batch>& out) {
    for (Batch& b : out) b.verts.clear();
    size_t used = 0;
    std::lock_guard<std::mutex> g(gMutex);
    if (gLive == 0 || !VP) return;
    // the camera's right and up axes are the rows of the view-projection's rotation part (column-major: element (row r, col c) = VP[c * 4 + r])
    const Vector3 right = normalized(VP[0], VP[4], VP[8], Vector3(1.f, 0.f, 0.f));
    const Vector3 up    = normalized(VP[1], VP[5], VP[9], Vector3(0.f, 1.f, 0.f));

    struct Item { const Particle* p; float d2; };
    std::vector<Item> items;
    items.reserve((size_t)gLive);
    for (const Particle& p : gPool) {
        if (!p.alive) continue;
        const float dx = p.position.x - camPos.x, dy = p.position.y - camPos.y, dz = p.position.z - camPos.z;
        items.push_back({&p, dx * dx + dy * dy + dz * dz});
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {      // grouped by material, far to near inside a group
        if (a.p->emitter != b.p->emitter) return a.p->emitter < b.p->emitter;
        return a.d2 > b.d2;
    });

    const ParticleEmitter* cur = nullptr;
    Batch* batch = nullptr;
    for (const Item& it : items) {
        const Particle& p = *it.p;
        const ParticleEmitter& e = *p.emitter;
        if (&e != cur) {
            cur = &e;
            if (used >= out.size()) out.emplace_back();
            batch = &out[used++];
            batch->material = const_cast<ParticleMaterial*>(&e.material);
            batch->verts.clear();
        }
        const float t = p.age / p.lifetime;                                          // 0 at birth, 1 at death
        const float alpha = std::min(std::max(e.alphaStart + (e.alphaEnd - e.alphaStart) * t, 0.f), 1.f);
        const float half = 0.5f * p.scale * (1.f + (e.scaleEnd - 1.f) * t);
        const float cs = cosf(p.rotation) * half, sn = sinf(p.rotation) * half;
        // the quad's two half-axes, turned by the particle's rotation around the view direction
        const Vector3 ax(right.x * cs + up.x * sn, right.y * cs + up.y * sn, right.z * cs + up.z * sn);
        const Vector3 ay(up.x * cs - right.x * sn, up.y * cs - right.y * sn, up.z * cs - right.z * sn);
        const Vector3 c = p.position;
        const Vector3 bl(c.x - ax.x - ay.x, c.y - ax.y - ay.y, c.z - ax.z - ay.z);
        const Vector3 br(c.x + ax.x - ay.x, c.y + ax.y - ay.y, c.z + ax.z - ay.z);
        const Vector3 tr(c.x + ax.x + ay.x, c.y + ax.y + ay.y, c.z + ax.z + ay.z);
        const Vector3 tl(c.x - ax.x + ay.x, c.y - ax.y + ay.y, c.z - ax.z + ay.z);
        auto push = [&](const Vector3& v, float u, float w) {
            batch->verts.insert(batch->verts.end(), {v.x, v.y, v.z, u, w, p.color[0], p.color[1], p.color[2], alpha});
        };
        push(bl, 0.f, 1.f); push(br, 1.f, 1.f); push(tr, 1.f, 0.f);
        push(bl, 0.f, 1.f); push(tr, 1.f, 0.f); push(tl, 0.f, 0.f);
    }
    for (size_t i = used; i < out.size(); i++) out[i].material = nullptr;            // batches left over from a busier frame
}

int liveCount() { std::lock_guard<std::mutex> g(gMutex); return gLive; }

void clear() {
    std::lock_guard<std::mutex> g(gMutex);
    for (Particle& p : gPool) p.alive = false;
    gLive = 0;
}

}  // namespace ParticleSystem
}  // namespace TDWorld
