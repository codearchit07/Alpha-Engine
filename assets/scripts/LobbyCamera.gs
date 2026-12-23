package AlphaGame;

import AlphaEngine;

// =============================================================================
// LobbyCamera.gs — the Lobby scene's camera: fixed, looking at the row of party characters (LobbyStage.gs).
// Attached by the scene file: a <Script alpha:src="res://scripts/LobbyCamera.gsrc"/> on the node.
// The match camera is Camera.gs, which belongs to the World scene.
// =============================================================================
public class LobbyCamera : NodeScript {
    [Export("lobby.camHeight")] private float height = 1.5;     // metres above the stage
    [Export("lobby.camPitch")]  private float pitch = 0.04;     // radians; a little downward

    Camera3D camera;

    public void Awake() { camera = GetComponent<Camera3D>(); }

    public void LateUpdate(float dt) {
        if (camera == null) { return; }
        camera.Yaw = 0.0;       // yaw 0 looks down -Z; the characters stand in front of it
        camera.Pitch = pitch;
        transform.Position = Session.Stage + Vector3{0.0, height, Session.StageCamDist};
    }
}
