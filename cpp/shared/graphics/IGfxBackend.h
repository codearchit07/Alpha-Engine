// shared/graphics/IGfxBackend.h — execution side of the graphics split. The OpenGL backend is the only implementation
// that may touch GL; every method runs on the GL thread that owns the backend's context.
#pragma once
#include "shared/graphics/FramePlan.h"
#include "shared/graphics/GfxTypes.h"

namespace gfx {

class IGfxBackend {
public:
    virtual ~IGfxBackend() = default;

    // --- context lifecycle ---
    // A new context is current. Apply `opts`, fill `caps`, return false on failure.
    virtual bool contextCreated(const BackendOptions& opts, Caps& caps) = 0;
    // The context is gone or about to be. MUST NOT issue any GL call; forget every native name.
    virtual void contextLost() = 0;
    // Runtime option change at a frame boundary with a current context. Returns what must be rebuilt.
    virtual uint32_t reconfigure(const BackendOptions& opts) = 0;

    // --- resources (context must be current) ---
    virtual BackendResourceId createTexture(const TextureDesc& desc, const PixelBlock& pixels) = 0;   // null id = failure
    virtual void destroyTexture(BackendResourceId id) = 0;

    // Vertex data upload (stage 8.2a). Same rules as textures: null id = failure; the id is opaque to the extension.
    virtual BackendResourceId createGeometry(const GeometryDesc& desc, const GeometryBlock& data) = 0;
    virtual void destroyGeometry(BackendResourceId id) = 0;

    // --- frame ---
    virtual void beginFrame(uint32_t width, uint32_t height) = 0;
    virtual void beginPass(PassKind pass) = 0;
    virtual void drawBatch(PassKind pass, const BackendDrawItem* items, uint32_t count) = 0;
    virtual void drawUi(const UiSegment& segment) = 0;   // may be called several times between beginPass(Ui) and endPass(Ui)
    virtual void endPass(PassKind pass) = 0;
    virtual void endFrame() = 0;
    // Executes the sealed plan of the frame (called by finishFrame, Inline mode). The plan and everything it points to are
    // valid ONLY until this call returns: copy what you need, keep no pointer. Returning means the backend has consumed the
    // plan on the CPU side. It does NOT mean the GPU has finished the work and does NOT mean the frame was presented:
    // submission fences and presentation belong to finishFrame() and to later fence contracts (stage 4.3). Do not throw: if
    // execute() does throw, the extension discards the plan (never retries it) and the exception propagates to the caller.
    // Pure: every backend must say what it does with a plan (a backend that still draws through legacy pass calls overrides
    // this with an empty body on purpose).
    virtual void execute(const FramePlan&) = 0;
    // The FramePlan::kContractVersion this backend was written against. Checked when a context is created and by the factory.
    virtual uint32_t planContractVersion() const = 0;
    virtual void finishFrame() = 0;   // the blocking part (swap/sync); runs outside the SimLock window
};

}  // namespace gfx
