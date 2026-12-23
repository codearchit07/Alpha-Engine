package AlphaGame;

import AlphaEngine;

// =============================================================================
// FeedbackHud.gs - the feedback the player gets while playing.
//
//   hit marker     four white ticks (a vector style, Styles/hit_marker.xml) around the crosshair for every bullet of yours that hits an opponent; red and bigger for a headshot or an elimination
//   message line   "ELIMINATED Enemy_2  +25", "You were eliminated by Enemy_1" ... fades out after two seconds
//   sounds         optional: set the files below (e.g. "audio/hitmarker.wav"); empty = silent
//
// Attached to the HUD canvas in World_Scene.xml. Other scripts call the static Feedback.* methods directly (Bullet.gs, PlayerMover.gs, Enemy.gs);
// this script only reads that state every frame and drives the widgets (ui/match.xml: hit-white, hit-red, feed-text).
// =============================================================================
public class Feedback {
    public static float HitLeft = 0.0;          // seconds the hit marker is still shown
    public static bool HitStrong = false;       // headshot or elimination: the red, bigger marker
    public static float MessageLeft = 0.0;
    public static string Message = "";
    public static bool PlayHit = false;         // one-shot flags for the sounds (FeedbackHud plays them)
    public static bool PlayKill = false;

    // a bullet of the local player hit an opponent
    public static void Hit(bool head, bool kill) {
        HitLeft = 0.25;
        HitStrong = head || kill;
        if (kill) { PlayKill = true; } else { PlayHit = true; }
    }

    // the local player eliminated `victim` (and got `coins`)
    public static void Kill(string victim, int coins) {
        if (victim == null || victim == "") { victim = "enemy"; }
        Notify($"ELIMINATED  {victim}   +{coins}");
    }

    public static void Notify(string text) {
        Message = text;
        MessageLeft = 2.0;
    }

    public static void Reset() {
        HitLeft = 0.0;
        HitStrong = false;
        MessageLeft = 0.0;
        Message = "";
        PlayHit = false;
        PlayKill = false;
    }
}

public class FeedbackHud : NodeScript {
    [Export("feedback.hitSound")]  private string hitSound = "";        // played on every hit marker
    [Export("feedback.killSound")] private string killSound = "";       // played on an elimination
    [Export("feedback.markerSize")] private float markerSize = 30.0;    // the hit marker's resting size (it pops 40 % bigger)

    private Layout hitWhite = null;
    private Layout hitRed = null;
    private TextView feed = null;
    private float lastMarker = -1.0;
    private bool lastStrong = false;
    private float lastFeed = -1.0;
    private string shownFeed = "~";

    public void Awake() {
        Feedback.Reset();
        hitWhite = GetComponent<Layout>("hit-white");
        hitRed = GetComponent<Layout>("hit-red");
        if (hitWhite != null) { hitWhite.SetAlpha(0.0); }
        if (hitRed != null) { hitRed.SetAlpha(0.0); }
        feed = GetComponent<TextView>("feed-text");
    }

    public void Update(float dt) {
        TickSounds();
        TickMarker(dt);
        TickMessage(dt);
    }

    private void TickSounds() {
        if (Feedback.PlayHit) {
            Feedback.PlayHit = false;
            if (hitSound != "") { Audio.Play(hitSound, 0.8, 1.0, 0.03); }
        }
        if (Feedback.PlayKill) {
            Feedback.PlayKill = false;
            if (killSound != "") { Audio.Play(killSound, 1.0, 1.0, 0.0); }
        }
    }

    // the ticks pop (bigger, then settles) and fades over 0.25 s; the red one is for headshots and eliminations
    private void TickMarker(float dt) {
        if (Feedback.HitLeft > 0.0) { Feedback.HitLeft -= dt; }
        float t = Math.Max(Feedback.HitLeft, 0.0) / 0.25;
        Layout active = hitWhite;
        Layout other = hitRed;
        if (Feedback.HitStrong) { active = hitRed; other = hitWhite; }
        if (other != null && (t <= 0.0 || lastStrong != Feedback.HitStrong)) { other.SetAlpha(0.0); }
        if (active == null) { return; }
        if (t == lastMarker && lastStrong == Feedback.HitStrong) { return; }
        lastMarker = t;
        lastStrong = Feedback.HitStrong;
        active.SetAlpha(t);
        float size = markerSize * (1.0 + 0.4 * t);
        active.SetSize(size * 2.0, size * 2.0);
    }

    private void TickMessage(float dt) {
        if (feed == null) { return; }
        if (Feedback.MessageLeft > 0.0) { Feedback.MessageLeft -= dt; }
        if (Feedback.Message != shownFeed) {
            shownFeed = Feedback.Message;
            feed.SetText(shownFeed);
            lastFeed = -1.0;
        }
        float a = Math.Clamp(Feedback.MessageLeft / 0.5, 0.0, 1.0);        // full for 1.5 s, fades during the last 0.5 s
        if (Math.Abs(a - lastFeed) < 0.01) { return; }
        lastFeed = a;
        feed.SetAlpha(a);
    }
}
