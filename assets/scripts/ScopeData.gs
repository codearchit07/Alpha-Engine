package AlphaGame;

import AlphaEngine;

// ScopeData - one scope type (assets/Scopes/<Name>.toml). A weapon lists the scopes it supports (WeaponData.Scopes = ["Scope2X", "Scope4X"]); the player
// equips one of them (Weapon.CycleScope) and the camera and the HUD read it from here (the look sensitivity per scope is SensitivityData, picked by Label) - nothing about a scope is written into
// Camera.gs / Weapon.gs / Hud.gs. The scope the camera uses when a weapon lists none is CameraData.DefaultScope.
[AssetPackets("Scopes/")]
public class ScopeData : DataObject {
    [Export] public string Label = "1X";                  // the text on the scope button
    [Export] public float Zoom = 1.0;                     // magnification: 2 = the view is half as wide
    [Export] public string Overlay = "";                  // a picture (under assets/) drawn over the screen while scoped; empty = none
    [Export] public bool HideCrosshair = false;           // true: the overlay carries its own reticle, so the hip crosshair is hidden while scoped
}
