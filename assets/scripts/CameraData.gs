package AlphaGame;

import AlphaEngine;

// CameraData - the third-person camera tunables (assets/Cameras/<Name>.toml; the look sensitivity is SensitivityData, assets/Sensitivity/). Camera.gs uses "Default".
[AssetPackets("Cameras/")]
public class CameraData : DataObject {
    [Export] public int Order = 0;
    [Export] public float FovHorizontal = 90.0;
    [Export] public float FovMinVertical = 35.0;
    [Export] public float FovMaxVertical = 80.0;
    [Export] public float RightOffset = 0.383;
    [Export] public float RightOffsetADS = 0.4;
    [Export] public float EyeHeight = 1.56;
    [Export] public float Distance = 3.2;
    [Export] public float DistanceADS = 0.02;
    [Export] public float AdsForwardPush = 0.3;
    [Export] public float AdsSpeed = 0.35;
    [Export] public string DefaultScope = "ScopeIron";     // the scope (Scopes/<name>.toml) used when the weapon in hand lists none
    [Export] public float SpringArmRetractSpeed = 0.25;
    [Export] public float SpringArmExtendSpeed = 0.12;
    [Export] public float MinDistance = 0.0;       // the spring arm never pulls the eye closer than this to the shoulder (0 = it may reach it)
    [Export] public float Clearance = 0.2;         // how close the eye may get to a surface (the radius of the sphere the arm sweeps)
}
