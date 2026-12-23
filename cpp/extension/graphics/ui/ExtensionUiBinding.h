// extension/graphics/ui/ExtensionUiBinding.h — connects a UiRecorder to one GraphicsExtension instance: sealed segments go through
// submitUiSegment (frame-state checked, validated, forwarded to IGfxBackend::drawUi) and textures are resolved through the extension's
// own table, so handles of other instances are rejected and every drawn object is pinned for the frame's plan.
#pragma once
#include "extension/graphics/GraphicsExtension.h"
#include "extension/graphics/ui/UiRecorder.h"

namespace gfx {

class ExtensionUiBinding final : public IUiSegmentSink, public IUiTextureResolver {
public:
    explicit ExtensionUiBinding(GraphicsExtension& e) : e_(e) {}
    bool submit(const UiSegment& seg) override { return e_.submitUiSegment(seg); }
    UiTexResolve resolve(TextureHandle h, BackendResourceId& native) override { return e_.resolveUiTexture(h, native); }
private:
    GraphicsExtension& e_;
};

}  // namespace gfx
