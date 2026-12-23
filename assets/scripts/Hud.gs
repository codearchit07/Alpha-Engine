package AlphaGame;

import AlphaEngine;

// =============================================================================
// Hud.gs - the rules of the on-screen controls (a host script: attached to the HUD <Canvas> node of World_Scene.xml, whose views are ui/match.xml).
// The widgets (buttons, sticks, the crosshair and scope images) are XML; what they MEAN is decided here:
//   * btn-sprint / btn-scope are toggles: a tap flips them, firing / scoping / touching the move stick ends a sprint
//   * the scope overlay replaces the crosshair while scoped
//   * the hip-fire crosshair follows the bullet spread: its base size plus the width on screen of the cone the weapon's bullets are drawn from (movement and firing open it)
//   (the weapon slots, ammo, reload, backpack and store are Backpack.gs)
// Other scripts read the result: Session.Sprinting / Aiming / Firing, and the buttons' own On state.
// =============================================================================
public class Hud : NodeScript {
    private Button sprintBtn;
    private Button scopeBtn;
    private Button scopeNext;           // btn-scope-next: shows the equipped scope's label; a tap equips the weapon's next scope
    private Joystick moveStick;
    private Joystick fireStick;
    private ImageView crosshair;
    private ImageView scopeImg;
    private Weapon weapon;

    [Export("hud.crosshairMin")]    private float crosshairMin = 56.0;       // Alpha Units: the crosshair's width at zero spread; the bullet cone's width is added to it

    private bool sprinting = false;
    private bool scoped = false;
    private float walkRate = 0.0;       // 0..1, the move stick's push, smoothed (a sprint counts as full push)
    private float crosshairPx = 0.0;    // the crosshair's width now (pixels), eased toward the bullet spread
    private string shownOverlay = "";   // the scope picture loaded into img-scope
    private string shownLabel = "";     // the label on btn-scope-next

    public void Awake() {
        sprintBtn = GetComponent<Button>("btn-sprint");
        scopeBtn = GetComponent<Button>("btn-scope");
        scopeNext = GetComponent<Button>("btn-scope-next");
        moveStick = GetComponent<Joystick>("move-joystick");
        fireStick = GetComponent<Joystick>("fireJoy");
        crosshair = GetComponent<ImageView>("img-crosshair");
        scopeImg = GetComponent<ImageView>("img-scope");
    }

    public void Start() {
        FindWeapon();
    }

    // the player (and its weapon node) can be created after this script starts: look again until the weapon is found
    private void FindWeapon() {
        if (weapon != null) { return; }
        Node3D w = Scene.Find("PlayerWeapon");
        if (w != null) { weapon = w.GetComponent<Weapon>(); }
    }

    public void Update(float dt) {
        FindWeapon();
        bool firing = fireStick != null && fireStick.Held();
        bool moving = moveStick != null && moveStick.Held();

        if (sprintBtn != null && sprintBtn.ConsumeClick()) { sprinting = !sprinting; }
        if (scopeBtn != null && scopeBtn.ConsumeClick()) { scoped = !scoped; }
        if (scopeNext != null && scopeNext.ConsumeClick() && weapon != null) { weapon.CycleScope(); }
        if (moving || firing || scoped) { sprinting = false; }

        // publish the toggles: the buttons light up, other scripts read them
        if (sprintBtn != null) { sprintBtn.On = sprinting; }
        if (scopeBtn != null) { scopeBtn.On = scoped; }
        Session.Sprinting = sprinting;
        Session.Aiming = scoped;
        Session.Firing = firing && Session.PlayerAlive;      // an eliminated player fires nothing (the aim assist reads this)

        TickCrosshair(dt);
    }

    private void TickCrosshair(float dt) {
        // how hard the move stick is pushed
        float push = 0.0;
        if (moveStick != null) {
            float ax = moveStick.AxisX();
            float ay = moveStick.AxisY();
            push = Math.Sqrt(ax * ax + ay * ay);
            if (push > 1.0) { push = 1.0; }
        }
        if (sprinting) { walkRate = 1.0; }
        else { walkRate += (push - walkRate) * Math.Min(dt * 8.0, 1.0); }

        Session.MoveRate = walkRate;                       // the weapon widens its spread with it (Weapon.SpreadAngle)

        // The crosshair is the bullet spread: its width on screen = the width of the cone the bullets are drawn from. A cone of half-angle a
        // seen with a camera of vertical field of view v on a screen H pixels high is tan(a) / tan(v/2) * H pixels wide.
        float angle = 0.0;
        if (weapon != null) { angle = weapon.SpreadAngle(); }
        float wantPx = UI.Dp(crosshairMin);
        if (Session.Fov > 0.01) {
            wantPx += Math.Tan(angle) / Math.Tan(Session.Fov * 0.5) * UI.ScreenHeight();     // the cone's width on top of the base size: it always reacts
        }
        float rate = 14.0;                                 // opens fast, settles a little slower
        if (wantPx > crosshairPx) { rate = 30.0; }
        if (crosshairPx < 1.0) { crosshairPx = wantPx; }
        crosshairPx += (wantPx - crosshairPx) * Math.Min(dt * rate, 1.0);

        // the equipped scope (Scopes/<name>.toml) decides the overlay picture and whether the crosshair stays
        ScopeData sc = null;
        if (weapon != null) { sc = weapon.CurrentScope(); }
        string overlay = "";
        bool hideCross = false;
        if (sc != null) {
            overlay = sc.Overlay;
            hideCross = sc.HideCrosshair;
            if (scopeNext != null && sc.Label != shownLabel) {
                shownLabel = sc.Label;
                scopeNext.Label = sc.Label;
            }
        }
        if (scopeImg != null) {
            if (overlay != "" && overlay != shownOverlay) {
                shownOverlay = overlay;
                scopeImg.SetImage(overlay);
            }
            scopeImg.Visible = scoped && overlay != "";
        }
        bool showCross = !(scoped && hideCross);
        if (crosshair != null) { crosshair.Visible = showCross; }
        if (showCross && crosshair != null) {
            crosshair.SetSize(crosshairPx, crosshairPx);
        }
    }
}
