package AlphaGame;

import AlphaEngine;

// =============================================================================
// DebugPanel.gs - the debug panel of the match HUD (ui/match.xml, "debug-panel") and the HUD switches it drives. All of it is XML + this script:
// there is no native UI code. The Settings button (btn-settings) opens / closes the panel; every slider / switch row is bound to one engine value by
// name (Engine.GetFloat / SetFloat / GetBool / SetBool, see Runtime/EngineBindings.cpp); the live stats lines refresh a few times a second.
// The HUD pieces the switches control are shown / hidden here: tv-fps (Show FPS), hp-row (Show HP), img-shadow-debug (Shadow map preview).
// Host: the <Canvas> node of the HUD in World_Scene.xml.
// =============================================================================
public class DebugPanel : NodeScript {
    private Layout panel;
    private Button settingsBtn;
    private Button closeBtn;
    private Button pageBtn;
    private TextView fpsText;
    private TextView hpLabel;
    private ProgressBar hpBar;
    private Layout hpRow;
    private ImageView shadowImg;

    private string[] fKey = new string[22];
    private int[] fDec = new int[22];
    private Slider[] fSlider = new Slider[22];
    private TextView[] fValue = new TextView[22];
    private string[] bKey = new string[21];
    private Switch[] bSwitch = new Switch[21];
    private TextView[] stat = new TextView[7];
    private TextView[] prof = new TextView[13];      // the profiler box (top left, shown with Show Profiler): one row per Engine.ProfilerLine
    private Layout profBox;
    private float profTimer = 0.0;

    private float statTimer = 0.0;
    private float fpsTimer = 0.0;

    public void Awake() {
        panel = GetComponent<Layout>("debug-panel");
        settingsBtn = GetComponent<Button>("btn-settings");
        closeBtn = GetComponent<Button>("dbg-close");
        pageBtn = GetComponent<Button>("dbg-open-settings");
        fpsText = GetComponent<TextView>("tv-fps");
        hpRow = GetComponent<Layout>("hp-row");
        shadowImg = GetComponent<ImageView>("img-shadow-debug");
        for (int i = 0; i < 7; i++) { stat[i] = GetComponent<TextView>($"dbg-stat-{i}"); }
        profBox = GetComponent<Layout>("profiler-box");
        for (int i = 0; i < 13; i++) { prof[i] = GetComponent<TextView>($"prof-{i}"); }
        BindFloat(0, "shadow.softness", "shadow-softness", 2);
        BindFloat(1, "shadow.darkness", "shadow-darkness", 2);
        BindFloat(2, "shadow.ambientFill", "shadow-ambientFill", 2);
        BindFloat(3, "shadow.bias", "shadow-bias", 3);
        BindFloat(4, "shadow.range", "shadow-range", 0);
        BindFloat(5, "light.sun", "light-sun", 2);
        BindFloat(6, "light.ambient", "light-ambient", 2);
        BindFloat(7, "light.fog", "light-fog", 4);
        BindFloat(8, "light.exposure", "light-exposure", 2);
        BindFloat(9, "light.gamma", "light-gamma", 2);
        BindFloat(10, "camera.eyeHeight", "camera-eyeHeight", 2);
        BindFloat(11, "camera.distance", "camera-distance", 2);
        BindFloat(12, "perf.lodFull", "perf-lodFull", 0);
        BindFloat(13, "perf.lodHalf", "perf-lodHalf", 0);
        BindFloat(14, "perf.lodLow", "perf-lodLow", 0);
        BindFloat(15, "perf.drawDistance", "perf-drawDistance", 0);
        BindFloat(16, "perf.animSpeed", "perf-animSpeed", 2);
        BindFloat(17, "audio.master", "audio-master", 2);
        BindFloat(18, "audio.music", "audio-music", 2);
        BindFloat(19, "audio.sfx", "audio-sfx", 2);
        BindBool(0, "shadow.enabled", "shadow-enabled");
        BindBool(1, "shadow.far", "shadow-far");
        BindBool(2, "shadow.preview", "shadow-preview");
        BindBool(3, "world.skybox", "world-skybox");
        BindBool(4, "ui.scaleToScreen", "ui-scaleToScreen");
        BindBool(5, "perf.gpuSkinning", "perf-gpuSkinning");
        BindBool(6, "perf.bindPose", "perf-bindPose");
        BindBool(7, "perf.animLod", "perf-animLod");
        BindBool(8, "perf.shadowCull", "perf-shadowCull");
        BindBool(9, "gameplay.hitboxes", "gameplay-hitboxes");
        BindBool(10, "gameplay.colliders", "gameplay-colliders");
        BindBool(11, "hud.fps", "hud-fps");
        BindBool(12, "hud.hp", "hud-hp");
        BindBool(13, "shadow.mid", "shadow-mid");           // A/B switches for the profiler box: flip one and watch the GPU / frame rows
        BindBool(14, "render.pbr", "render-pbr");
        BindBool(15, "render.post", "render-post");
        BindBool(16, "render.sort", "render-sort");
        BindBool(17, "render.prepass", "render-prepass");
        BindBool(18, "render.texlod", "render-texlod");
        BindBool(19, "render.dynres", "render-dynres");       // dynamic resolution (engine_config.toml [Render] dynamicResolution)
        BindFloat(20, "render.profile", "render-profile", 0); // rendering profile: 0 low, 1 balanced, 2 high
        BindFloat(21, "render.targetFps", "render-targetFps", 0);
        Refresh();
        ApplyHud();
    }

    private void BindFloat(int i, string key, string id, int dec) {
        fKey[i] = key;
        fDec[i] = dec;
        fSlider[i] = GetComponent<Slider>("dbg-f-" + id);
        fValue[i] = GetComponent<TextView>("dbg-v-" + id);
    }

    private void BindBool(int i, string key, string id) {
        bKey[i] = key;
        bSwitch[i] = GetComponent<Switch>("dbg-b-" + id);
    }

    // shows the engine's current values in every row (does not count as a change)
    private void Refresh() {
        for (int i = 0; i < 22; i++) {
            if (fSlider[i] == null) { continue; }
            float v = Engine.GetFloat(fKey[i]);
            fSlider[i].SetValue(v);
            fValue[i].Text = Fmt(v, fDec[i]);
        }
        for (int i = 0; i < 21; i++) {
            if (bSwitch[i] != null) { bSwitch[i].SetOn(Engine.GetBool(bKey[i])); }
        }
    }

    // the HUD pieces the "Show ..." switches control
    private void ApplyHud() {
        if (fpsText != null) { fpsText.Visible = Engine.GetBool("hud.fps"); }
        bool profOn = Engine.GetBool("hud.profiler");       // the profiler box: Settings > Show Profiler (off by default)
        if (profBox != null) { profBox.Visible = profOn; }
        Engine.ProfilerEnable(profOn);                       // the GPU timing only runs while the box is visible
        if (hpRow != null) { hpRow.Visible = Engine.GetBool("hud.hp"); }
        if (shadowImg != null) { shadowImg.Visible = Engine.GetBool("shadow.preview"); }
    }

    public void Update(float dt) {
        if (settingsBtn != null && settingsBtn.ConsumeClick()) { Toggle(); }
        if (closeBtn != null && closeBtn.ConsumeClick()) { Toggle(); }
        if (pageBtn != null && pageBtn.ConsumeClick()) {                 // the full settings page (ui/settings.xml, a canvas of this scene)
            if (panel != null) { panel.Visible = false; }
            UI.Push("settings");
        }

        if (shadowImg != null && shadowImg.Visible) { shadowImg.ShowShadowMap(); }    // the map exists after the first shadow pass

        fpsTimer += dt;
        if (fpsTimer >= 0.25) {
            fpsTimer = 0.0;
            if (fpsText != null) { fpsText.Text = "FPS: " + Fmt(Engine.Fps(), 0); }
            ApplyHud();                                                  // the settings page can change these too
        }

        // The profiler box is part of the HUD (Show Profiler), not of the panel: it refreshes with the panel closed too.
        profTimer += dt;
        if (profTimer >= 0.5 && profBox != null && profBox.Visible) {
            profTimer = 0.0;
            for (int i = 0; i < 13; i++) { if (prof[i] != null) { prof[i].Text = Engine.ProfilerLine(i); } }
        }

        if (panel == null || !panel.Visible) { return; }

        for (int i = 0; i < 22; i++) {
            Slider s = fSlider[i];
            if (s != null && s.ConsumeChanged()) {
                Engine.SetFloat(fKey[i], s.Value);
                fValue[i].Text = Fmt(s.Value, fDec[i]);
            }
        }
        bool hudChanged = false;
        for (int i = 0; i < 21; i++) {
            Switch w = bSwitch[i];
            if (w != null && w.ConsumeChanged()) {
                Engine.SetBool(bKey[i], w.IsOn());
                hudChanged = true;
            }
        }
        if (hudChanged) { ApplyHud(); }

        statTimer += dt;
        if (statTimer >= 0.25) {
            statTimer = 0.0;
            for (int i = 0; i < 7; i++) { if (stat[i] != null) { stat[i].Text = Engine.StatLine(i); } }
        }
    }

    private void Toggle() {
        if (panel == null) { return; }
        panel.Visible = !panel.Visible;
        if (panel.Visible) { Refresh(); UI.Toast("Debug panel opened"); }
        else { UI.Toast("Debug panel closed"); }
    }

    // v with `d` decimals (v >= 0 in every row)
    private string Fmt(float v, int d) {
        float p = 1.0;
        for (int i = 0; i < d; i++) { p = p * 10.0; }
        int n = (int)(v * p + 0.5);
        int whole = (int)(n / p);
        if (d == 0) { return "" + whole; }
        int frac = n - (int)(whole * p);
        string f = "" + frac;
        while (f.Length() < d) { f = "0" + f; }
        return whole + "." + f;
    }
}
