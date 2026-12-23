package AlphaGame;

import AlphaEngine;

// WeaponData - one weapon, a DataObject (Unity ScriptableObject). assets/Weapons/<Name>.toml; this replaces weapon.cfg.
// Weapon buttons follow `Order`. Angles are in degrees (...Deg). Load: Assets.LoadDataObject<WeaponData>("Rifle").
[AssetPackets("Weapons/")]
public class WeaponData : DataObject {
    [Export] public int Order = 0;
    [Export] public string WeaponName = "";
    // ammunition: a magazine (MagazineSize rounds), spare rounds (ReserveAmmo, what the weapon starts with and what a purchase brings), a reload
    [Export] public int MagazineSize = 30;         // rounds in one magazine; a full one is loaded when the weapon is first taken
    [Export] public int ReserveAmmo = 90;          // spare rounds carried besides the magazine
    [Export] public float ReloadTime = 2.0;        // seconds a reload takes (the weapon cannot fire meanwhile; switching weapons cancels it)
    [Export] public string Icon = "";              // the weapon-slot picture (an image under assets/, white silhouette on transparent); empty = the slot shows the weapon name
    [Export] public int Price = 500;               // coins in the Store
    // ── trigger: how a pull of the fire stick becomes shots ──
    [Export] public string FireMode = "Auto";             // "Auto": hold to keep firing at Rof | "Single": one shot per pull | "Burst": BurstCount shots per pull
    [Export] public int BurstCount = 3;                   // Burst: shots per pull
    [Export] public float BurstInterval = 0.0;            // Burst: seconds between the shots of a burst (0 = 1 / Rof)
    [Export] public float BurstPause = 0.3;               // Burst / Single: seconds after the last shot before the next pull is accepted
    [Export] public int Pellets = 1;                      // rays per shot (a shotgun: several); Damage is per pellet
    // ── scopes: the names of the scope files (Scopes/<name>.toml) this weapon supports. In the toml: Scopes = ["Scope2X", "Scope4X"] (the loader hands
    // an array of strings over as one comma-joined string; ScopeNames() splits it). Empty = only CameraData.DefaultScope ──
    [Export] public string Scopes = "";
    [Export] public float Rof = 10.0;
    [Export] public int Damage = 1;
    [Export] public float BulletSpeed = 500.0;
    [Export] public float Range = 200.0;           // hitscan: a shot hits what its ray reaches within this distance (metres)
    [Export] public string MuzzleSound = "audio/gun.wav";      // played at every shot (a file under assets/, or a bare name)
    [Export] public float MuzzleVolume = 1.0;
    [Export] public float MuzzlePitch = 1.0;
    [Export] public float MuzzlePitchVariance = 0.03;     // +/- random pitch so repeated shots differ
    // aim assist: only while the crosshair is already on an attackable collider (an enemy's head or body hit-box); then the camera is eased toward it
    [Export] public bool AimAssist = true;
    [Export] public float AimRange = 25.0;       // metres: the assist fades with distance and is gone at this range (strong up close, none far away)
    [Export] public float AimStrength = 4.0;      // how hard it pulls: the angle to the point, times this, per second (0 = none; ~3 gentle .. ~8 firm)
    [Export] public float AimScale = 1.0;
    [Export] public float FireDelay = 0.0;
    [Export] public bool RecoilEnabled = true;    // master switch of ALL recoil (camera and weapon) below; the debug "no recoil" switch turns it and the spread off
    // bullet spread: every shot goes to a random point of a cone around the crosshair. Half-angle of the cone = base + movement + firing;
    // the crosshair on screen is drawn exactly that big.
    [Export] public float SpreadDeg = 0.5;        // standing still, hip fire (degrees)
    [Export] public float SpreadAdsDeg = 0.12;    // scoped
    [Export] public float SpreadMoveDeg = 0.7;    // + this at full running speed (scaled by how hard the player moves)
    [Export] public float SpreadShotDeg = 0.3;    // + this per shot fired: the cone opens while firing ...
    [Export] public float SpreadMaxDeg = 3.0;     // ... up to this much ...
    [Export] public float SpreadRecovery = 8.0;   // ... and closes again by SpreadMaxDeg * this per second
    [Export] public float SpreadYawDeg = 0.1;     // extra random sideways error of each shot (degrees)
    [Export] public float HeadshotMult = 2.0;     // damage multiplier of a bullet that hits the head

    // ── CAMERA RECOIL: what a shot does to the VIEW (Camera.gs). RecoilEnabled is the master switch of all recoil; CameraRecoilEnabled this part only ──
    [Export] public bool CameraRecoilEnabled = true;
    [Export] public float CameraRecoilPitchDeg = 0.8;     // every shot lifts the camera this much (degrees) ...
    [Export] public float CameraRecoilYawDeg = 0.3;       // ... sways it up to this much to either side ...
    [Export] public float CameraRecoilRollDeg = 0.5;      // ... and twists (rolls) it up to this much either way; the twist springs back at once
    // (no automatic compensation: the lift stays until the player drags the camera down)

    // ── WEAPON RECOIL: what a shot does to the weapon MODEL in the hand (WeaponMotion.gs). Distances in the model's own space (the hand node scales
    // them by 0.4); the barrel points along -Z, so a positive Back pushes the weapon toward the shooter. A reversed turn: use a negative angle ──
    [Export] public bool WeaponRecoilEnabled = true;
    [Export] public float WeaponRecoilBack = 0.05;        // kick back along the barrel per shot
    [Export] public float WeaponRecoilPitchDeg = 4.0;     // muzzle rise per shot (degrees)
    [Export] public float WeaponRecoilYawDeg = 1.0;       // random turn to either side per shot
    [Export] public float WeaponRecoilRollDeg = 1.5;      // random twist to either side per shot
    [Export] public float WeaponRecoilMax = 4.0;          // the kick of a burst piles up to this many shots' worth, no more
    [Export] public float WeaponRecoilRise = 50.0;        // 1/s: how fast the model follows a kick (higher = snappier)
    [Export] public float WeaponRecoilRecover = 14.0;     // 1/s: how fast it settles back (the kick halves every 1/this seconds)

    // ── WEAPON SWAY: the weapon model's motion with the player (WeaponMotion.gs) ──
    [Export] public bool SwayEnabled = true;
    [Export] public float SwayIdleDeg = 0.35;             // breathing: the weapon drifts this much (degrees) while standing ...
    [Export] public float SwayIdleSpeed = 1.1;            // ... this many cycles per second
    [Export] public float SwayMoveDeg = 1.4;              // walking / running bob: the weapon rocks this much (degrees) ...
    [Export] public float SwayMoveBob = 0.012;            // ... and moves this far along the barrel
    [Export] public float SwayMoveSpeed = 6.5;            // ... this many steps per second at full speed (a sprint is 1.4x)
    [Export] public float SwayLookDeg = 1.2;              // turning the camera swings the weapon this many degrees per rad/s of the turn (it lags behind) ...
    [Export] public float SwayLookMaxDeg = 5.0;           // ... up to this much
    [Export] public float SwayFollow = 12.0;              // 1/s: how fast the look swing follows (lower = a lazier weapon)
    [Export] public float SwayAdsScale = 0.25;            // scoped: all the sway (not the recoil) is scaled by this
    [Export] public NodeObject WeaponPrefab;      // the prefab of this weapon (an inactive template: Scene.InstantiateAt(WeaponPrefab, pos, rot))

    // the scope names as a list
    public string[] ScopeNames() {
        if (Scopes == "") { return new string[0]; }
        return Scopes.Split(",");
    }
}
