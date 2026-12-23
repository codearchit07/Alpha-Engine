package AlphaGame;

import AlphaEngine;

// =============================================================================
// WeaponMotion.gs - how the weapon MODEL in the hand moves: WEAPON RECOIL and WEAPON SWAY.
// (The CAMERA's recoil - the view lifting, swaying and twisting - is Camera.gs; the toml keys are told apart by their prefix:
//  CameraRecoil* = the view, WeaponRecoil* = this model, Sway* = this model's idle / walking / turning motion. Weapons/<name>.toml.)
//
// Attached next to Weapon.gs on the player's weapon node (Player.prefab.xml). Each frame it offsets the equipped model's local transform
// (the model is a child of the hand node: the offsets are in the model's own space, the barrel along -Z) from the base it was instantiated with:
//   * WEAPON RECOIL: every shot Weapon.gs counts adds a kick (back along the barrel, muzzle rise, a random turn and twist). The kick piles up over a
//     burst (up to WeaponRecoilMax shots), the model follows it at WeaponRecoilRise and settles at WeaponRecoilRecover.
//   * WEAPON SWAY: breathing (SwayIdle*), a walking bob that grows with how hard the player moves (SwayMove*, Session.MoveRate), and a lag behind the
//     camera's turn (SwayLook*, Session.LookYawRate); all scaled by SwayAdsScale while scoped.
// =============================================================================
public class WeaponMotion : NodeScript {
    private Weapon weapon = null;
    private WeaponData data = null;
    private Node3D model = null;               // the model in hand
    private Vector3 basePos = Vector3{};       // its transform when it was found: the offsets go on top of it
    private Vector3 baseRot = Vector3{};
    private int lastShots = 0;

    // the recoil of the weapon model: [0] back (metres), [1] pitch, [2] yaw, [3] roll (degrees). The target jumps with a shot and decays; the shown value follows it
    private float[] recoilTarget = new float[4];
    private float[] recoilShown = new float[4];

    private float clock = 0.0;                 // seconds, drives the breathing
    private float bobPhase = 0.0;              // the walking bob
    private float lookYaw = 0.0;               // the look swing (degrees), eased toward what the turn asks
    private float lookPitch = 0.0;

    // a per-second easing: the fraction of the gap closed in dt when the gap halves every 1/rate seconds
    private float Ease(float rate, float dt) {
        return 1.0 - Math.Pow(0.5, rate * dt);
    }

    // a new model came into the hand (or none): put the old one back where it was, remember the new one's base, start from rest
    private void Rebind(Node3D next) {
        if (model != null) {
            model.Transform.Position = basePos;
            model.Transform.Rotation = baseRot;
        }
        model = next;
        data = null;
        for (int i = 0; i < 4; i++) {
            recoilTarget[i] = 0.0;
            recoilShown[i] = 0.0;
        }
        lookYaw = 0.0;
        lookPitch = 0.0;
        if (model == null || weapon.Index() < 0) { return; }
        data = Assets.LoadDataObject<WeaponData>(weapon.Name(weapon.Index()));
        basePos = model.Transform.Position;
        baseRot = model.Transform.Rotation;
    }

    // `shots` bullets have just left the weapon: kick the model
    private void AddRecoil(int shots) {
        if (!data.WeaponRecoilEnabled || !data.RecoilEnabled || Session.NoRecoil) { return; }
        for (int i = 0; i < shots; i++) {
            recoilTarget[0] += data.WeaponRecoilBack;
            recoilTarget[1] += data.WeaponRecoilPitchDeg;
            recoilTarget[2] += Random.Range(-1.0, 1.0) * data.WeaponRecoilYawDeg;
            recoilTarget[3] += Random.Range(-1.0, 1.0) * data.WeaponRecoilRollDeg;
        }
        float cap = Math.Max(data.WeaponRecoilMax, 1.0);        // a burst piles up to this many shots' worth
        recoilTarget[0] = Math.Clamp(recoilTarget[0], -data.WeaponRecoilBack * cap, data.WeaponRecoilBack * cap);
        recoilTarget[1] = Math.Clamp(recoilTarget[1], -Math.Abs(data.WeaponRecoilPitchDeg) * cap, Math.Abs(data.WeaponRecoilPitchDeg) * cap);
        recoilTarget[2] = Math.Clamp(recoilTarget[2], -Math.Abs(data.WeaponRecoilYawDeg) * cap, Math.Abs(data.WeaponRecoilYawDeg) * cap);
        recoilTarget[3] = Math.Clamp(recoilTarget[3], -Math.Abs(data.WeaponRecoilRollDeg) * cap, Math.Abs(data.WeaponRecoilRollDeg) * cap);
    }

    private void TickRecoil(float dt) {
        float settle = Math.Pow(0.5, dt * data.WeaponRecoilRecover);
        float rise = Ease(data.WeaponRecoilRise, dt);
        for (int i = 0; i < 4; i++) {
            recoilTarget[i] *= settle;
            recoilShown[i] += (recoilTarget[i] - recoilShown[i]) * rise;
        }
    }

    public void LateUpdate(float dt) {
        if (weapon == null) {
            weapon = GetComponent<Weapon>();
            if (weapon == null) { return; }
        }
        Node3D now = weapon.Model();
        if (now != model) { Rebind(now); }
        if (model == null || data == null) { return; }

        int shots = weapon.ShotCount();
        if (shots != lastShots) {
            if (shots > lastShots) { AddRecoil(shots - lastShots); }
            lastShots = shots;
        }
        TickRecoil(dt);

        // sway
        float pitch = 0.0;
        float yaw = 0.0;
        float roll = 0.0;
        float back = 0.0;
        if (data.SwayEnabled) {
            float scale = 1.0;
            if (Session.Aiming) { scale = data.SwayAdsScale; }
            clock += dt;
            float breath = Math.Sin(clock * Mathf.TwoPi * data.SwayIdleSpeed);
            float drift = Math.Sin(clock * Mathf.TwoPi * data.SwayIdleSpeed * 0.63 + 1.3);
            pitch += breath * data.SwayIdleDeg * scale;
            yaw += drift * data.SwayIdleDeg * 0.6 * scale;
            roll += breath * data.SwayIdleDeg * 0.4 * scale;

            float move = Session.MoveRate;                       // 0..1, a sprint counts as full
            float stepRate = data.SwayMoveSpeed;
            if (Session.Sprinting) { stepRate = stepRate * 1.4; }
            bobPhase += dt * stepRate * move;
            float bob = Math.Sin(bobPhase * Mathf.TwoPi);
            float bobSide = Math.Sin(bobPhase * Mathf.PI);       // half the step rate: the weapon rocks from side to side
            pitch += Math.Abs(bob) * data.SwayMoveDeg * 0.5 * move * scale;
            yaw += bobSide * data.SwayMoveDeg * move * scale;
            roll += bobSide * data.SwayMoveDeg * 0.6 * move * scale;
            back += bob * data.SwayMoveBob * move * scale;

            // the weapon lags behind the camera's turn (the sign of SwayLookDeg tells which way it swings)
            float wantYaw = Math.Clamp(Session.LookYawRate * data.SwayLookDeg, -data.SwayLookMaxDeg, data.SwayLookMaxDeg) * scale;
            float wantPitch = Math.Clamp(Session.LookPitchRate * data.SwayLookDeg, -data.SwayLookMaxDeg, data.SwayLookMaxDeg) * scale;
            float follow = Ease(data.SwayFollow, dt);
            lookYaw += (wantYaw - lookYaw) * follow;
            lookPitch += (wantPitch - lookPitch) * follow;
            yaw += lookYaw;
            pitch += lookPitch;
        }

        model.Transform.Position = basePos + Vector3{0.0, 0.0, recoilShown[0] + back};
        model.Transform.Rotation = baseRot + Vector3{pitch + recoilShown[1], yaw + recoilShown[2], roll + recoilShown[3]};
    }
}
