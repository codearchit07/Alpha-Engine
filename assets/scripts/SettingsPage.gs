package AlphaGame;

import AlphaEngine;

// =============================================================================
// SettingsPage.gs - the settings page (ui/settings.xml, the "settings" canvas of the World scene; opened with UI.Push("settings") from the debug
// panel). Back pops it; the five check boxes are engine switches by name (Engine.GetBool / SetBool). The debug switches / test actions on this page
// are polled by DebugActions.gs (settings-sw1..3, btn-full-heal / btn-kill-enemies / btn-respawn). No native UI code.
// =============================================================================
public class SettingsPage : NodeScript {
    private Button back;
    private Checkbox[] box = new Checkbox[5];
    private string[] key = new string[5];

    public void Awake() {
        back = GetComponent<Button>("settings-back");
        key[0] = "hud.fps";
        key[1] = "hud.hp";
        key[2] = "shadow.preview";
        key[3] = "gameplay.hitboxes";
        key[4] = "hud.profiler";
        for (int i = 0; i < 5; i++) {
            box[i] = GetComponent<Checkbox>($"settings-cb{i + 1}");
            if (box[i] != null) { box[i].SetChecked(Engine.GetBool(key[i])); }
        }
    }

    public void Update(float dt) {
        if (UI.CurrentScreen() != "settings") { return; }
        if (back != null && back.ConsumeClick()) { UI.Pop(); return; }
        for (int i = 0; i < 5; i++) {
            Checkbox c = box[i];
            if (c != null && c.ConsumeChanged()) {
                Engine.SetBool(key[i], c.IsChecked());
                if (c.IsChecked()) { UI.Toast("On"); } else { UI.Toast("Off"); }
            }
        }
    }
}
