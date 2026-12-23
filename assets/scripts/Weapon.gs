package AlphaGame;

import AlphaEngine;
import lang;

// =============================================================================
// Weapon.gs - the weapon, entirely in G#. It is a script ON the weapon node: the Capsule3D "Weapon" in
// World_Scene.xml, attached to the player's hand bone (attachTo / attachBone). Nothing weapon-related is native.
//
//   PlayerMover.gs:  weapon.Pull(dt, firing, origin, aimDir, shooter)   every fixed step
//                    weapon.Equip(i)                                    when a weapon button is tapped
//   Bullet.gs / AimAssist.gs / Camera.gs read its numbers: Damage(), HeadshotMult(), AimStrength(), AimScale(), SpreadAngle() ...
//
// Stats are the WeaponData DataObjects of assets/Weapons/<Name>.toml (WeaponData.gs). Their `Order` is the order of the weapon
// buttons. Angles are written in degrees ("SpreadShotDeg", "CameraRecoilPitchDeg").
// The shot sound is the weapon's own file (WeaponData.MuzzleSound), played with Audio.Play.
// =============================================================================
public class Weapon : NodeScript {
    private Dictionary<string, Node3D> models = new Dictionary<string, Node3D>();   // weapon name -> its model, instantiated on first use
    private Node3D currentModel = null;
    private Node3D muzzle = null;           // the "Muzzle" node of the equipped weapon's prefab (where a shot's beam starts)
    private int count = 0;
    private int index = -1;
    private bool everEquipped = false;

    // ammunition, per weapon (kept while it is not in hand): rounds in the magazine / spare rounds, by weapon name
    private Dictionary<string, int> magOf = new Dictionary<string, int>();
    private Dictionary<string, int> reserveOf = new Dictionary<string, int>();
    private Dictionary<string, int> scopeOf = new Dictionary<string, int>();    // weapon name -> the index of the scope equipped on it
    private int magSize = 30;
    private float reloadTime = 2.0;
    private bool reloading = false;
    private float reloadLeft = 0.0;

    // the equipped weapon
    private float rof = 10.0;
    private int damage = 1;
    private float bulletSpeed = 500.0;
    private float range = 200.0;          // hitscan reach (metres)
    private bool aimAssist = true;
    private float aimStrength = 4.0;       // how hard the aim assist pulls (1/s: the angle to the point times this)
    private float aimRange = 25.0;
    private float aimScale = 1.0;
    private float fireDelay = 0.0;
    // trigger mode: 0 = Auto (hold), 1 = Single (one shot per pull), 2 = Burst (burstCount shots per pull)
    private int fireMode = 0;
    private int burstCount = 3;
    private float burstInterval = 0.07;     // seconds between the shots of a burst
    private float burstPause = 0.3;         // seconds after the last shot of a pull before the next pull is accepted
    private int pellets = 1;                // rays per shot
    private string scopeList = "";          // the scope names this weapon supports (comma-joined, WeaponData.Scopes)
    private bool recoilEnabled = true;
    private float spreadHip = 0.0087;      // bullet spread, half-angle of the cone (radians): standing, hip fire
    private float spreadAds = 0.0021;      // scoped
    private float spreadMove = 0.0122;     // + at full running speed
    private float spreadShot = 0.0052;     // + per shot fired ...
    private float spreadMax = 0.052;       // ... up to this much ...
    private float spreadRecovery = 8.0;    // ... shrinking by spreadMax * this per second
    private float spreadYaw = 0.0017;      // extra random sideways error per shot
    private float headshotMult = 2.0;      // damage multiplier of a hit on the head (Bullet.gs)
    // CAMERA RECOIL (the view; Camera.gs reads it). The weapon MODEL's recoil and sway are WeaponMotion.gs.
    private bool cameraRecoilEnabled = true;
    private float cameraRecoilPitch = 0.0079;      // camera lift per shot, up (radians)
    private float cameraRecoilRoll = 0.0087;       // camera twist per shot, either way (radians)
    private int shotCount = 0;                     // shots fired since the start: WeaponMotion.gs watches it to kick the model
    private float cameraRecoilYaw = 0.0021;        // camera sway per shot, either side (radians)
    private string muzzleSound = "";
    private float muzzleVolume = 1.0;
    private float muzzlePitch = 1.0;
    private float muzzleVariance = 0.0;

    private float cone = 0.0;              // the part of the spread that firing added (radians)
    private float pendingCameraRecoilPitch = 0.0;  // kick of the shots fired since Camera.gs last took it
    private float pendingCameraRecoilYaw = 0.0;
    private float pendingCameraRecoilRoll = 0.0;

    // trigger state
    private float rofTimer = 0.0;
    private float fireDelayTimer = 0.0;
    private bool wasFiring = false;
    private int burstLeft = 0;             // shots of the running burst still to fire
    private float burstTimer = 0.0;
    private float cooldown = 0.0;          // Single / Burst: seconds until the next pull is accepted
    private bool armed = false;            // a Single / Burst pull is waiting out the wind-up delay
    private Bullet bulletPool = null;      // the Bullet.gs on the beam node: it casts the ray and shows the beam

    public void Awake() {
        count = Assets.DataObjectCount<WeaponData>();
    }

    public void Start() {
        Equip(Prefs.GetInt("weapon.index", 0));       // the last selected weapon (kept across app restarts)
    }

    public void FixedUpdate(float dt) {
        if (reloading) {
            reloadLeft -= dt;
            if (reloadLeft <= 0.0) { FinishReload(); }
        }
        // the cone firing opened relaxes between shots
        if (cone > 0.0) { cone = Math.Max(0.0, cone - spreadMax * spreadRecovery * dt); }
    }

    // The bullet spread right now: the half-angle (radians) of the cone every shot is drawn from = the base spread (scoped or hip) + what
    // moving adds + what firing added. Hud.gs draws the crosshair exactly that big, so what you see is where the bullets can land.
    public float SpreadAngle() {
        if (Session.NoRecoil) { return 0.0; }
        float a = spreadHip;
        if (Session.Aiming) { a = spreadAds; }
        float air = 0.0;
        if (Session.Airborne) { air = spreadMove * 1.5; }              // a jump opens the cone
        return a + spreadMove * Session.MoveRate + air + cone;
    }

    // ── choosing a weapon ────────────────────────────────────────────────────
    // the number of weapons in Weapons/*.toml. Asked lazily: the HUD and the player script ask in THEIR Start, which can run before this
    // script's own Awake (the weapon node is created with the player), and a 0 there hid every weapon slot.
    public int Count() {
        if (count == 0) { count = Assets.DataObjectCount<WeaponData>(); }
        return count;
    }
    public int Index() { return index; }

    public string Name(int i) {
        if (i < 0 || i >= count) { return "Default"; }
        return Assets.DataObjectName<WeaponData>(i);
    }

    // The weapon's model is its prefab (WeaponData.WeaponPrefab), instantiated under this hand node the first time it is equipped.
    private void ShowModel(WeaponData d) {
        if (currentModel != null) { currentModel.Active = false; }
        currentModel = null;
        if (d == null) { return; }
        Node3D m = models.GetOrDefault(d.AssetName, null);
        if (m == null) {
            string path = d.GetResource("WeaponPrefab");
            if (path == "") { return; }
            m = Scene.InstantiateChild(path, d.AssetName + "Model", Node);
            if (m == null) { Debug.Warn("Weapon: could not instantiate " + path); return; }
            models.Put(d.AssetName, m);
        }
        m.Active = true;
        currentModel = m;
        muzzle = FindMuzzle(m);
    }

    // the child named "Muzzle" of a weapon model (an empty node at the barrel's tip, placed in the weapon prefab)
    private Node3D FindMuzzle(Node3D model) {
        if (model == null) { return null; }
        int n = model.ChildCount();
        for (int i = 0; i < n; i++) {
            Node3D c = model.Child(i);
            if (c != null && c.Name == "Muzzle") { return c; }
        }
        return null;
    }

    // where a shot leaves the weapon: the Muzzle node, else the hand holding it
    private Vector3 MuzzlePosition() {
        if (muzzle != null) { return muzzle.WorldPosition; }
        return Node.WorldPosition;
    }

    public void Equip(int i) {
        if (count <= 0) { return; }
        if (i < 0) { i = 0; }
        if (i >= count) { i = count - 1; }
        if (i == index) { return; }
        index = i;
        Prefs.SetInt("weapon.index", index);

        WeaponData d = Assets.LoadDataObject<WeaponData>(Name(index));
        if (d != null) {
            rof = d.Rof;
            damage = d.Damage;
            bulletSpeed = d.BulletSpeed;
            range = d.Range;
            aimAssist = d.AimAssist;
            aimStrength = d.AimStrength;
            aimRange = d.AimRange;
            aimScale = d.AimScale;
            fireDelay = d.FireDelay;
            fireMode = ParseFireMode(d.FireMode);
            burstCount = Math.Max(d.BurstCount, 1);
            burstInterval = d.BurstInterval;
            if (burstInterval <= 0.0) { burstInterval = 1.0 / Math.Max(d.Rof, 0.1); }
            burstPause = Math.Max(d.BurstPause, 0.0);
            pellets = Math.Max(d.Pellets, 1);
            scopeList = d.Scopes;
            recoilEnabled = d.RecoilEnabled;
            spreadHip = Math.ToRadians(d.SpreadDeg);
            spreadAds = Math.ToRadians(d.SpreadAdsDeg);
            spreadMove = Math.ToRadians(d.SpreadMoveDeg);
            spreadShot = Math.ToRadians(d.SpreadShotDeg);
            spreadMax = Math.ToRadians(d.SpreadMaxDeg);
            spreadRecovery = d.SpreadRecovery;
            spreadYaw = Math.ToRadians(d.SpreadYawDeg);
            headshotMult = d.HeadshotMult;
            cameraRecoilPitch = Math.ToRadians(d.CameraRecoilPitchDeg);
            cameraRecoilYaw = Math.ToRadians(d.CameraRecoilYawDeg);
            cameraRecoilRoll = Math.ToRadians(d.CameraRecoilRollDeg);
            cameraRecoilEnabled = d.CameraRecoilEnabled;
            muzzleSound = d.MuzzleSound;
            muzzleVolume = d.MuzzleVolume;
            muzzlePitch = d.MuzzlePitch;
            muzzleVariance = d.MuzzlePitchVariance;
            magSize = Math.Max(d.MagazineSize, 1);
            reloadTime = Math.Max(d.ReloadTime, 0.1);
            if (!magOf.ContainsKey(d.AssetName)) {                       // first time in hand: a full magazine and the starting reserve
                magOf.Put(d.AssetName, magSize);
                reserveOf.Put(d.AssetName, Math.Max(d.ReserveAmmo, 0));
            }
        } else { Debug.Warn("Weapon: no WeaponData '" + Name(index) + "' (assets/Weapons/)"); }
        ShowModel(d);
        cone = 0.0;
        rofTimer = 0.0;
        fireDelayTimer = 0.0;
        burstLeft = 0;
        armed = false;
        cooldown = 0.0;
        reloading = false;                                               // a reload does not follow a weapon into a swap
        reloadLeft = 0.0;

        everEquipped = true;
    }

    // ── ammunition and reload ────────────────────────────────────────────────
    private string CurrentKey() { return Name(index); }
    public int MagSize() { return magSize; }
    public int AmmoMag() { return (int)magOf.GetOrDefault(CurrentKey(), 0); }
    public int AmmoReserve() { return (int)reserveOf.GetOrDefault(CurrentKey(), 0); }

    // the magazine / spare rounds of the weapon NAMED `name` (a weapon never taken in hand yet still shows its full magazine and starting reserve)
    public int AmmoMagOf(string name) {
        if (magOf.ContainsKey(name)) { return (int)magOf.GetOrDefault(name, 0); }
        WeaponData d = Assets.LoadDataObject<WeaponData>(name);
        if (d == null) { return 0; }
        return d.MagazineSize;
    }
    public int AmmoReserveOf(string name) {
        if (reserveOf.ContainsKey(name)) { return (int)reserveOf.GetOrDefault(name, 0); }
        WeaponData d = Assets.LoadDataObject<WeaponData>(name);
        if (d == null) { return 0; }
        return d.ReserveAmmo;
    }
    public bool Reloading() { return reloading; }
    public float ReloadProgress() {
        if (!reloading) { return 0.0; }
        return Math.Clamp(1.0 - reloadLeft / reloadTime, 0.0, 1.0);
    }

    // the weapon NAMED `name` (not necessarily the one in hand) gets `rounds` more spare rounds (a purchase, a pickup)
    public void GiveAmmo(string name, int rounds) {
        if (rounds <= 0) { return; }
        reserveOf.Put(name, (int)reserveOf.GetOrDefault(name, 0) + rounds);
    }

    // start a reload: only with a missing round in the magazine and a spare one in the bag
    public bool Reload() {
        if (reloading || index < 0) { return false; }
        if (AmmoMag() >= magSize || AmmoReserve() <= 0) { return false; }
        reloading = true;
        reloadLeft = reloadTime;
        return true;
    }

    private void FinishReload() {
        reloading = false;
        reloadLeft = 0.0;
        string key = CurrentKey();
        int mag = (int)magOf.GetOrDefault(key, 0);
        int reserve = (int)reserveOf.GetOrDefault(key, 0);
        int take = Math.Min(magSize - mag, reserve);
        if (take < 0) { take = 0; }
        magOf.Put(key, mag + take);
        reserveOf.Put(key, reserve - take);
    }

    // nothing in hand (the last weapon was dropped): the model is hidden and the trigger does nothing
    public void Holster() {
        reloading = false;
        reloadLeft = 0.0;
        ShowModel(null);
        index = -1;
    }
    public bool Armed() { return index >= 0; }

    // the index of the weapon called `name` in Weapons/*.toml (-1 = none)
    public int IndexOf(string name) {
        int n = Count();
        for (int i = 0; i < n; i++) { if (Assets.DataObjectName<WeaponData>(i) == name) { return i; } }
        return -1;
    }

    public float Rof() { return rof; }
    public int Damage() { return damage; }
    public float BulletSpeed() { return bulletSpeed; }
    public float Range() { return range; }
    public bool AimAssist() { return aimAssist && Session.AimAssist; }
    public float AimStrength() { return aimStrength; }
    public float AimRange() { return aimRange; }
    public float AimScale() { return aimScale; }
    public float FireDelay() { return fireDelay; }
    public float HeadshotMult() { return headshotMult; }

    // the CAMERA recoil of the shots fired since the last call (Camera.gs applies it): up, a little sideways, and a twist
    // for WeaponMotion.gs: the model in hand and how many shots have left it
    public Node3D Model() { return currentModel; }
    public int ShotCount() { return shotCount; }

    public float TakeCameraRecoilPitch() {
        float k = pendingCameraRecoilPitch;
        pendingCameraRecoilPitch = 0.0;
        return k;
    }
    public float TakeCameraRecoilYaw() {
        float k = pendingCameraRecoilYaw;
        pendingCameraRecoilYaw = 0.0;
        return k;
    }
    public float TakeCameraRecoilRoll() {
        float k = pendingCameraRecoilRoll;
        pendingCameraRecoilRoll = 0.0;
        return k;
    }

    // ── firing ───────────────────────────────────────────────────────────────
    // Called every fixed step by the shooter: wind-up delay, then the rate-of-fire countdown; every due shot flies.
    public void Pull(float dt, bool firing, Vector3 origin, Vector3 aimDir, Node3D shooter) {
        bool press = firing && !wasFiring;
        wasFiring = firing;
        if (index < 0) { return; }                                        // nothing in hand
        if (cooldown > 0.0) { cooldown -= dt; }
        if (reloading) {                                                  // no shooting while the magazine is being changed; a burst is cut off
            burstLeft = 0;
            armed = false;
            if (firing) { return; }
        }
        if (fireMode == 0) { PullAuto(dt, press, firing, origin, aimDir, shooter); }
        else { PullDiscrete(dt, press, origin, aimDir, shooter); }
    }

    private int ParseFireMode(string name) {
        string n = name.ToLower();
        if (n == "single") { return 1; }
        if (n == "burst") { return 2; }
        return 0;
    }

    // Auto: hold the trigger and every due shot flies (wind-up delay first, then the rate-of-fire countdown)
    private void PullAuto(float dt, bool press, bool firing, Vector3 origin, Vector3 aimDir, Node3D shooter) {
        if (press) { fireDelayTimer = fireDelay; }
        if (!firing) {
            rofTimer = 0.0;
            return;
        }
        if (reloading) { return; }
        if (AmmoMag() <= 0) { Reload(); return; }                         // empty: start the reload (nothing if there is no spare round)
        if (fireDelayTimer > 0.0) {
            fireDelayTimer -= dt;
            if (fireDelayTimer > 0.0) { return; }
            rofTimer = 0.0;
        }
        rofTimer -= dt;
        float interval = 1.0;
        if (rof > 0.0) { interval = 1.0 / rof; }
        int guard = 0;
        while (rofTimer <= 0.0 && guard < 8) {
            if (AmmoMag() <= 0) { Reload(); break; }
            Shoot(origin, aimDir, shooter);
            rofTimer += interval;
            guard++;
        }
    }

    // Single / Burst: a PULL (the trigger going down) fires one shot or a whole burst; holding it fires nothing more - release and pull again.
    // A burst, once begun, completes even if the trigger is released. After the last shot the weapon waits burstPause (and never faster than its Rof).
    private void PullDiscrete(float dt, bool press, Vector3 origin, Vector3 aimDir, Node3D shooter) {
        if (press && burstLeft == 0 && !armed && cooldown <= 0.0 && !reloading) {
            if (AmmoMag() <= 0) { Reload(); return; }
            armed = true;
            fireDelayTimer = fireDelay;
        }
        if (armed) {
            if (fireDelayTimer > 0.0) {
                fireDelayTimer -= dt;
                if (fireDelayTimer > 0.0) { return; }
            }
            armed = false;
            Shoot(origin, aimDir, shooter);
            if (fireMode == 2 && burstCount > 1) {
                burstLeft = burstCount - 1;
                burstTimer = burstInterval;
            } else {
                cooldown = Math.Max(burstPause, 1.0 / Math.Max(rof, 0.1));
            }
            return;
        }
        if (burstLeft > 0) {
            burstTimer -= dt;
            if (burstTimer > 0.0) { return; }
            if (AmmoMag() <= 0) {                                         // the magazine ran dry mid-burst
                burstLeft = 0;
                cooldown = burstPause;
                Reload();
                return;
            }
            Shoot(origin, aimDir, shooter);
            burstLeft--;
            burstTimer += burstInterval;
            if (burstLeft == 0) { cooldown = Math.Max(burstPause, 1.0 / Math.Max(rof, 0.1)); }
        }
    }

    // one shot: spread + recoil (the spread cone grows, the camera kicks), sound, then Bullet.Hitscan casts the ray (+ a tracer)
    private void Shoot(Vector3 origin, Vector3 aimDir, Node3D shooter) {
        if (bulletPool == null) {
            Node3D template = Scene.Find("BulletBeam");          // the Line3D beam node in World_Scene.xml carries Bullet.gs
            if (template != null) { bulletPool = template.GetComponent<Bullet>(); }
            if (bulletPool == null) { return; }
        }
        Vector3 shot = Spread(aimDir);                          // the first pellet; the cone grows once per shot
        Audio.Play(muzzleSound, muzzleVolume, muzzlePitch, muzzleVariance);
        magOf.Put(CurrentKey(), AmmoMag() - 1);
        bulletPool.Hitscan(shooter, MuzzlePosition(), origin, shot, range, damage, headshotMult);
        for (int p = 1; p < pellets; p++) {                     // the other pellets of a shotgun shot: each its own direction inside the cone
            bulletPool.Hitscan(shooter, MuzzlePosition(), origin, Scatter(aimDir), range, damage, headshotMult);
        }
        shotCount++;
        if (recoilEnabled && cameraRecoilEnabled && !Session.NoRecoil) {
            pendingCameraRecoilPitch += cameraRecoilPitch;
            pendingCameraRecoilYaw += Random.Range(-1.0, 1.0) * cameraRecoilYaw;
            float side = 1.0;
            if (Random.Value() < 0.5) { side = -1.0; }
            pendingCameraRecoilRoll += side * cameraRecoilRoll * Random.Range(0.6, 1.0);        // the camera twists a little either way with every bullet
        }
    }

    // A direction inside the current cone around `dir`, without growing the cone (the extra pellets of a shot)
    private Vector3 Scatter(Vector3 dir) {
        Vector3 d = dir.Normalize();
        Vector3 right = d.Cross(Vector3{0.0, 1.0, 0.0});
        if (right.Length() < 0.001) { right = Vector3{1.0, 0.0, 0.0}; }
        right = right.Normalize();
        Vector3 up = right.Cross(d).Normalize();
        float r = SpreadAngle() * Math.Sqrt(Random.Value());
        float a = Random.Value() * Mathf.TwoPi;
        float side = r * Math.Cos(a);
        float lift = r * Math.Sin(a);
        Vector3 shot = Vector3{d.X + right.X * side + up.X * lift,
                               d.Y + right.Y * side + up.Y * lift,
                               d.Z + right.Z * side + up.Z * lift};
        return shot.Normalize();
    }

    // ── scopes: the weapon lists the scopes it supports (WeaponData.Scopes); one is equipped at a time ──
    private string[] ScopeNamesOf() {
        if (scopeList == "") { return new string[0]; }
        return scopeList.Split(",");
    }
    public int ScopeCount() { return ScopeNamesOf().Length; }
    public int ScopeIndex() {
        int n = ScopeNamesOf().Length;
        if (n == 0) { return 0; }
        int i = (int)scopeOf.GetOrDefault(CurrentKey(), 0);
        if (i < 0 || i >= n) { i = 0; }
        return i;
    }
    // equip the next scope of this weapon (wraps around); a weapon with 0 or 1 scope keeps the one it has
    public void CycleScope() {
        int n = ScopeNamesOf().Length;
        if (n <= 1) { return; }
        scopeOf.Put(CurrentKey(), (ScopeIndex() + 1) % n);
    }
    // the equipped scope's data; the weapon lists none -> CameraData.DefaultScope
    public ScopeData CurrentScope() {
        string[] names = ScopeNamesOf();
        if (names.Length > 0) {
            ScopeData s = Assets.LoadDataObject<ScopeData>(names[ScopeIndex()]);
            if (s != null) { return s; }
        }
        CameraData cd = Assets.LoadDataObject<CameraData>("Default");
        if (cd == null) { return null; }
        return Assets.LoadDataObject<ScopeData>(cd.DefaultScope);
    }

    // This shot's direction: `dir` bent by a random amount inside the current cone, plus a little fixed sideways jitter.
    // Then the cone grows for the next shot.
    public Vector3 Spread(Vector3 dir) {
        Vector3 d = dir.Normalize();
        if (Session.NoRecoil) { return d; }

        Vector3 right = d.Cross(Vector3{0.0, 1.0, 0.0});
        if (right.Length() < 0.001) { right = Vector3{1.0, 0.0, 0.0}; }
        right = right.Normalize();
        Vector3 up = right.Cross(d).Normalize();

        // a random point of the cone (uniform over its disc) + a little extra sideways error
        float r = SpreadAngle() * Math.Sqrt(Random.Value());
        float a = Random.Value() * Mathf.TwoPi;
        float side = r * Math.Cos(a) + Random.Range(-1.0, 1.0) * spreadYaw;
        float lift = r * Math.Sin(a);
        Vector3 shot = Vector3{d.X + right.X * side + up.X * lift,
                                   d.Y + right.Y * side + up.Y * lift,
                                   d.Z + right.Z * side + up.Z * lift};

        cone = Math.Min(cone + spreadShot, spreadMax);          // firing opens the cone
        return shot.Normalize();
    }
}
