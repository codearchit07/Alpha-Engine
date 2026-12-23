package AlphaGame;

import AlphaEngine;

// =============================================================================
// SensitivityData - how fast the look drag turns the camera (assets/Sensitivity/<Name>.toml; Camera.gs reads "Default").
// The look sensitivity lives ONLY here: not in CameraData, not in the scope files. Every value is radians per dragged pixel.
//   HipFire*   no scope, not aiming down sights
//   Ads*       aiming down the weapon's own iron sights (a weapon that lists no scope)
//   Scope2X / 4X / 8X*   looking through that optic (the scope's Label, Scopes/<Name>.toml, picks the row)
//   FireDragScale        multiplier while the fire stick is held and dragged (fine aim); the weapon's AimScale is applied on top
// =============================================================================
[AssetPackets("Sensitivity/")]
public class SensitivityData : DataObject {
    [Export] public float HipFireHorizontal = 0.0032;
    [Export] public float HipFireVertical = 0.0032;
    [Export] public float AdsHorizontal = 0.0030;
    [Export] public float AdsVertical = 0.0030;
    [Export] public float Scope2XHorizontal = 0.0024;
    [Export] public float Scope2XVertical = 0.0024;
    [Export] public float Scope4XHorizontal = 0.0016;
    [Export] public float Scope4XVertical = 0.0016;
    [Export] public float Scope8XHorizontal = 0.0009;
    [Export] public float Scope8XVertical = 0.0009;
    [Export] public float FireDragScale = 0.8;

    // the left / right sensitivity through the scope with this Label ("" or an unknown label = the iron sights)
    public float Horizontal(string scopeLabel) {
        if (scopeLabel == "2X") { return Scope2XHorizontal; }
        if (scopeLabel == "4X") { return Scope4XHorizontal; }
        if (scopeLabel == "8X") { return Scope8XHorizontal; }
        return AdsHorizontal;
    }

    // the up / down sensitivity through the scope with this Label
    public float Vertical(string scopeLabel) {
        if (scopeLabel == "2X") { return Scope2XVertical; }
        if (scopeLabel == "4X") { return Scope4XVertical; }
        if (scopeLabel == "8X") { return Scope8XVertical; }
        return AdsVertical;
    }
}
