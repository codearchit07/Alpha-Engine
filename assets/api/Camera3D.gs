package AlphaEngine;
// The engine camera's VIEW values (GetComponent<Camera3D>()): where it looks and how wide. Nothing else lives here.
//   * WHERE the camera is = this node's transform. Camera.gs makes it a child of the player (SetParent) and sets
//     transform.Position as an offset LOCAL to the player, so it follows the player rigidly.
//   * The rig (look input, follow offset, ADS, spring arm, lobby) is Camera.gs; there is no distance, shoulder offset,
//     sensitivity or eye property: those are the script's own fields.
public native class Camera3D : Node3D {
    public native float Yaw { get; set; }
    public native float Pitch { get; set; }
    public native float Roll { get; set; }          // radians: a tilt about the view axis (the recoil twitch of a shot); 0 = level
    // VERTICAL field of view in radians. Because phones differ in shape, set it from the HORIZONTAL one you want:
    //     Fov = 2 * Math.Atan(Math.Tan(horizontal / 2) / Aspect)          (Camera.gs does exactly this)
    public native float Fov { get; set; }
    // width / height of the view the renderer projects with (e.g. 2.22 on a 20:9 phone held sideways)
    public native float Aspect { get; }
    // Follow-rig values written on the <Camera3D alpha:eyeHeight alpha:distance alpha:rightOffset> element of the scene / prefab
    // (alpha:fovDefault, alpha:maxPitch, alpha:minPitch are read by the engine). Camera.gs reads them live.
    public native float EyeHeight { get; set; }
    public native float Distance { get; set; }
    public native float RightOffset { get; set; }

    public native void RotateBy(float dYaw, float dPitch);
    public native Vector3 Forward();
    public native void Shake(float amount, float seconds);
    public native void ShakeStep(float dt);
}
