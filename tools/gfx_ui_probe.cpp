// tools/gfx_ui_probe.cpp — build probe, NOT part of the app (it lives outside cpp/, so buildA7.sh never compiles it).
// The UI recorder is header-only; this translation unit instantiates it together with its extension binding so that the strict-warning
// build, the undefined-symbol scan (no GL/EGL/Android/JNI/OpenSL) and the no-global-state check all cover the real code.
#include "extension/graphics/ui/ExtensionUiBinding.h"
#include "extension/graphics/text/FontManager.h"
#include "extension/graphics/scene/SceneCollector.h"
#include "extension/graphics/render/PlanLowering.h"

namespace gfx {
void uiRecorderProbe(GraphicsExtension& e) {
    ExtensionUiBinding bind(e);
    UiRecorder r(bind, bind);
    FontManager fm(e);   // Stage 6: the text layer is instantiated here too (symbol scan + no-global-state check)
    r.setTextProvider(&fm);
    struct Src : IGlyphSource { bool metrics(FontMetrics& m) override { m.ascender = 1; return true; } bool rasterize(uint32_t, GlyphBitmap&) override { return false; } void endRasterize() override {} };
    FontDesc fd; fd.pixelSize = 8; FontResult fr = fm.createFont(std::unique_ptr<IGlyphSource>(new Src), fd);
    float tw; GlyphInfo gi; fm.measure(fr.handle, "x", tw); fm.lookupGlyph(fr.handle, 'x', gi); fm.prepareGlyphs(fr.handle, "x"); fm.collectRetired(); fm.destroyFont(fr.handle);
    r.begin(1, 1);
    UiQuadEx q; r.quadEx(q);
    UiVertex v[3] = {}; r.tris(v, 3, TextureHandle(), 0);
    r.setClip(ClipRect{0, 0, 1, 1}); r.setBlend(UiBlend::Additive); r.clearClip();
    // Stage 7: the scene layer (mesh/scene store, static bake, culling, skin prep, collector) is instantiated here too
    {
        scene::MeshStore ms(e.instanceId()); scene::SceneStore ss(e.instanceId(), ms);
        scene::MeshDesc md; md.vertices.resize(3); md.parts.push_back(scene::MeshPartDesc{0, 3, -1});
        scene::ProxyDesc pd; pd.mesh = ms.createMesh(md).handle; scene::ProxyHandle ph = ss.create(pd).handle;
        float bone[16] = {}; ss.setSkinPose(ph, bone, 0);
        std::shared_ptr<const scene::SceneSnapshot> snap = ss.commit();
        scene::StaticBatchSet bs; scene::bakeStaticBatches(*snap, ms, scene::BatchConfig(), bs);
        scene::CameraDesc cam; scene::PreparedScene ps; scene::collectScene(*snap, bs, ms, cam, scene::CollectorConfig(), ps);
        // Stage 8: render graph, planner and lowering
        render::RenderPlan rp; render::planScene(ps, bs, ms, cam, render::PlannerConfig(), rp);
        struct NullResolver : render::IPlanResourceResolver {
            GeometryHandle chunkGeometry(uint32_t, bool) override { return GeometryHandle(); }
            GeometryHandle dynamicGeometry(MeshHandle) override { return GeometryHandle(); }
        } nr;
        render::LoweredPlan lpl; render::LowerReport lr; render::lowerToSubmission(rp, nr, lpl, lr);
    }
    r.text(fr.handle, "x", 0, 0, 0, 0);
    r.flush(); r.end();
}
}  // namespace gfx
