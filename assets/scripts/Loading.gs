package AlphaGame;

import AlphaEngine;

// =============================================================================
// Loading.gs - the loading screen (ui/loading.xml). The engine draws NO loading UI: the Java splash screen covers the start-up (until the first
// scene is ready) and this script covers every scene switch after that. It sits on the PERSISTENT overlay canvas (declared in the first scene:
// <Canvas alpha:ui="loading_canvas" alpha:overlay="true" alpha:persistent="true">), so it survives Single loads and keeps updating while a scene
// loads (the game itself does not step then). The canvas has GhostTouch off: a finger on it is swallowed.
//
// It shows while SceneManager.IsLoading() and ends only when the new scene is READY: the engine finished loading AND the scene's own scripts finished
// setting it up (Session.SceneReady, set by MatchSpawner / LobbyScreen after they spawn / build), then a short hold on 100%.
// A scene whose scripts never report is let go readyTimeout seconds after the engine finished, so the screen can never hang.
// =============================================================================
public class Loading : NodeScript {
    [Export] private float minShowTime = 1.2;      // seconds: a very fast load does not flash the screen
    [Export] private float barSpeed = 5.0;         // how fast the bar catches up with the real progress (per second)
    [Export] private float holdAtFull = 0.35;      // seconds the bar stays at 100% before the screen goes
    [Export] private float readyTimeout = 12.0;    // seconds after the engine finished loading before a silent scene is let go
    [Export] private float tipEvery = 3.2;         // seconds per tip

    private Layout screen;           // the full-screen layout inside the canvas
    private Layout canvasRoot;       // the overlay canvas itself (modal: swallows every touch while it is shown)
    private ProgressBar bar;
    private TextView label;
    private TextView percent;
    private TextView modeText;
    private TextView tipText;
    private TextView partyTitle;
    private TextView[] partyName = new TextView[4];
    private TextView[] partyState = new TextView[4];

    private string[] tips = new string[8];
    private int tipIndex = 0;
    private float tipTimer = 0.0;

    private bool shown = false;
    private float shownFor = 0.0;
    private float shownProgress = 0.0;
    private float doneFor = 0.0;       // seconds since the engine finished loading
    private float fullFor = 0.0;       // seconds the bar has been at ~100% with the scene ready

    public void Awake() {
        screen = GetComponent<Layout>("loading-screen");
        canvasRoot = GetComponent<Layout>("loading-canvas");
        bar = GetComponent<ProgressBar>("loading-bar");
        label = GetComponent<TextView>("loading-label");
        percent = GetComponent<TextView>("loading-percent");
        modeText = GetComponent<TextView>("loading-mode");
        tipText = GetComponent<TextView>("loading-tip");
        partyTitle = GetComponent<TextView>("loading-party-title");
        for (int i = 0; i < 4; i++) {
            partyName[i] = GetComponent<TextView>($"loading-party-name-{i}");
            partyState[i] = GetComponent<TextView>($"loading-party-state-{i}");
        }
        if (screen == null || bar == null || label == null || percent == null) {
            Debug.Error("Loading: ui/loading.xml must define loading-screen, loading-bar, loading-label and loading-percent");
        }
        tips[0] = "Armor soaks damage: wear a Vest and a Helmet.";
        tips[1] = "Pick the scope for the distance: 2X close, 8X far.";
        tips[2] = "Headshots deal extra damage.";
        tips[3] = "Reload behind cover. A dry magazine costs you the fight.";
        tips[4] = "A shotgun fires bursts of pellets: stay close.";
        tips[5] = "A sniper fires one shot at a time: make it count.";
        tips[6] = "Throw a Molotov to clear a room.";
        tips[7] = "Drag the camera down to fight the recoil.";
    }

    // what the screen says about this load: the mode and the party
    private void FillContext() {
        if (modeText != null) { modeText.Text = Lobby.ModeName(); }
        int size = Lobby.PartySize();
        if (partyTitle != null) { partyTitle.Text = "SQUAD " + size + "/" + Lobby.PartyMax(); }
        for (int i = 0; i < 4; i++) {
            if (partyName[i] == null || partyState[i] == null) { continue; }
            if (i < size) { partyName[i].Text = Lobby.SlotName(i); }
            else { partyName[i].Text = ""; }
            partyState[i].Text = "";
        }
    }

    private void ShowTip() {
        if (tipText != null) { tipText.Text = tips[tipIndex]; }
    }

    public void Update(float dt) {
        if (screen == null) { return; }
        bool loading = SceneManager.IsLoading();
        if (loading && !shown) {
            shown = true;
            shownFor = 0.0;
            shownProgress = 0.0;
            doneFor = 0.0;
            fullFor = 0.0;
            tipIndex = (tipIndex + 1) % 8;
            tipTimer = 0.0;
            Session.SceneReady = false;      // the incoming scene reports when it has set itself up
            FillContext();
            ShowTip();
            if (canvasRoot != null) { canvasRoot.Visible = true; }
            screen.Visible = true;
        }
        if (!shown) { return; }

        shownFor += dt;
        tipTimer += dt;
        if (tipTimer >= tipEvery) {
            tipTimer = 0.0;
            tipIndex = (tipIndex + 1) % 8;
            ShowTip();
        }

        // the bar follows the engine's load; once that is done it waits for the scene's own setup, creeping to 100% only when the scene is ready
        float target = 1.0;
        if (loading) { target = SceneManager.LoadProgress() * 0.9; }
        else if (!Session.SceneReady) { target = 0.96; }
        float k = barSpeed * dt;
        if (k > 1.0) { k = 1.0; }
        shownProgress += (target - shownProgress) * k;
        bar.Progress = shownProgress;
        percent.Text = (int)(shownProgress * 100.0 + 0.5) + "%";
        if (loading) { label.Text = SceneManager.LoadLabel(); }
        else if (!Session.SceneReady) { label.Text = "Preparing the match..."; }
        else { label.Text = "Ready"; }

        if (loading) { return; }
        doneFor += dt;
        bool ready = Session.SceneReady || doneFor >= readyTimeout;
        if (ready && shownProgress >= 0.985) { fullFor += dt; }
        for (int i = 0; i < 4; i++) {
            if (partyState[i] != null && partyName[i] != null && partyName[i].Text != "") {
                if (ready) { partyState[i].Text = "READY"; } else { partyState[i].Text = "LOADING"; }
            }
        }
        if (ready && fullFor >= holdAtFull && shownFor >= minShowTime) {
            shown = false;
            screen.Visible = false;
            if (canvasRoot != null) { canvasRoot.Visible = false; }
        }
    }
}
