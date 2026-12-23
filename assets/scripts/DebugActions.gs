package AlphaGame;

import AlphaEngine;

// =============================================================================
// DebugActions.gs — the test actions and debug switches of the debug panel / settings page: full heal, kill all enemies,
// reset the player to spawn, god mode, no recoil, aim assist. There is no native code behind these widgets any more; they
// only exist with ids and this script polls them. The switch values live in Session (GodMode / NoRecoil / AimAssist).
//
// Attached by the scene file: a <Script alpha:src="res://scripts/DebugActions.gsrc"/> on the node.
//   "Debug": { "Create": true, "Scripts": ["DebugActions.gs"] }
// Events are polled once per frame: btn.ConsumeClick().
// =============================================================================
public class DebugActions : NodeScript {
    // each action has a button in the debug panel and one on the settings page
    private Button panelHeal;
    private Button panelKill;
    private Button panelReset;
    private Button panelLeave;          // "Back to lobby": loads the Lobby scene (SceneManager, mode Single)
    private Button pageHeal;
    private Button pageKill;
    private Button pageReset;

    private Switch panelGod;
    private Switch panelRecoil;
    private Switch panelAim;
    private Switch pageGod;
    private Switch pageRecoil;
    private Switch pageAim;

    private int healAmount = 999999;

    public void Awake() {
        panelHeal = GetComponent<Button>("dbg-full-heal");
        panelKill = GetComponent<Button>("dbg-kill-enemies");
        panelReset = GetComponent<Button>("dbg-respawn");
        panelLeave = GetComponent<Button>("dbg-leave-match");
        pageHeal = GetComponent<Button>("btn-full-heal");
        pageKill = GetComponent<Button>("btn-kill-enemies");
        pageReset = GetComponent<Button>("btn-respawn");

        panelGod = GetComponent<Switch>("dbg-god");
        panelRecoil = GetComponent<Switch>("dbg-norecoil");
        panelAim = GetComponent<Switch>("dbg-aimassist");
        pageGod = GetComponent<Switch>("settings-sw1");
        pageRecoil = GetComponent<Switch>("settings-sw2");
        pageAim = GetComponent<Switch>("settings-sw3");
        ShowSwitch(panelGod, pageGod, Session.GodMode);
        ShowSwitch(panelRecoil, pageRecoil, Session.NoRecoil);
        ShowSwitch(panelAim, pageAim, Session.AimAssist);
    }

    private void ShowSwitch(Switch a, Switch b, bool v) {
        if (a != null) { a.SetOn(v); }
        if (b != null) { b.SetOn(v); }
    }

    // reads whichever of the two switches was flipped; keeps both showing the same value
    private bool PollSwitch(Switch a, Switch b, bool current, string label) {
        bool v = current;
        if (a != null && a.ConsumeChanged()) { v = a.IsOn(); }
        if (b != null && b.ConsumeChanged()) { v = b.IsOn(); }
        if (v != current) {
            ShowSwitch(a, b, v);
            if (v) { UI.Toast(label + ": ON"); } else { UI.Toast(label + ": OFF"); }
        }
        return v;
    }

    private bool Clicked(Button b) {
        if (b == null) { return false; }
        return b.ConsumeClick();
    }

    // leave the match: stop its music, forget the match's session state, and load the Lobby scene (the loading screen shows)
    private void LeaveMatch() {
        if (SceneManager.IsLoading()) { return; }
        Audio.StopLoop("match.music");
        Session.Reset();
        Session.State = GameState.Lobby;
        Scenes.LoadAsync("Lobby", SceneMode.Single);
    }

    public void Update(float dt) {
        if (Clicked(panelLeave)) { LeaveMatch(); return; }
        bool heal = Clicked(panelHeal);
        if (Clicked(pageHeal)) { heal = true; }
        bool kill = Clicked(panelKill);
        if (Clicked(pageKill)) { kill = true; }
        bool reset = Clicked(panelReset);
        if (Clicked(pageReset)) { reset = true; }

        Session.GodMode = PollSwitch(panelGod, pageGod, Session.GodMode, "God mode");
        Session.NoRecoil = PollSwitch(panelRecoil, pageRecoil, Session.NoRecoil, "No recoil");
        Session.AimAssist = PollSwitch(panelAim, pageAim, Session.AimAssist, "Aim assist");

        if (heal) { HealPlayer(); }
        if (kill) { KillAllEnemies(); }
        if (reset) { ResetPlayer(); }
    }

    private PlayerMover Player() {
        if (!Scene.HasPlayer()) { return null; }
        return Scene.Player().GetComponent<PlayerMover>();
    }

    private void HealPlayer() {
        PlayerMover p = Player();
        if (p == null) { return; }
        p.Heal(healAmount);
        UI.Toast("Healed to full");
    }

    private void ResetPlayer() {
        PlayerMover p = Player();
        if (p == null) { return; }
        p.ResetToSpawn();
        UI.Toast("Player reset to spawn");
    }

    // zeroes the health of every live enemy; Enemy.gs sees IsDead on its next tick and runs its own death
    private void KillAllEnemies() {
        int killed = 0;
        for (Node3D e in Roles.Enemies()) {
            if (e == null) { continue; }
            Character3D ch = e.GetComponent<Character3D>();
            Enemy enemy = e.GetComponent<Enemy>();
            if (ch == null || enemy == null || ch.Health <= 0) { continue; }
            Node3D by = null;
            if (Scene.HasPlayer()) { by = Scene.Player(); }
            enemy.TakeDamage(by, ch.Health);       // the enemy's own death handler runs (voice, hide, the kill count)
            killed++;
        }
        UI.Toast($"Killed {killed} enemies");
    }
}
