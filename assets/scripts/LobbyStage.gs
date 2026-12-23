package AlphaGame;

import AlphaEngine;

// =============================================================================
// LobbyStage.gs — the lobby's 3D stage: the terrain and the party's characters.
//
// Attached by the scene file: a <Script alpha:src="res://scripts/LobbyStage.gsrc"/> on the lobby canvas node of Levels/Lobby.xml.
//
// HOW IT WORKS
//   * Stages/Default.toml (StageData) says what the party stands on. With Terrain = "" the flat quad "Stage" of Lobby.xml is used; with a terrain
//     prefab (prefabs/LobbyTerrain.prefab.xml: your .glb as a StaticBody3D + MeshCollider3D) that prefab is instantiated and the flat quad is hidden.
//     The party stands at the stage spot (Session.Stage = StageData.Spot*); LobbyCamera.gs aims the camera at it.
//   * Four display characters are built from the local participant's character (Match.SpawnDisplay: same model / rig / scale, no AI, never an
//     enemy). Slot i is visible while i < Lobby.PartySize(); the visible ones are centred on the spot, so a lone player stands in the middle.
// =============================================================================
public class LobbyStage : NodeScript {
    private int Slots = 4;
    [Export("lobby.faceYaw")]   private float faceYaw = 0.0;    // degrees: which way they face (0 = toward the camera: it looks down -Z and yaw 0 faces +Z)
    [Export("lobby.idleSpeed")] private float idleSpeed = 0.0;    // 0 = idle pose

    Node3D[] chars = new Node3D[4];
    private bool[] made = new bool[4];
    private float retry = 0.0;
    private bool stageReady = false;
    private float spacing = 1.5;
    private int laidOutFor = -1;

    public void Update(float dt) {
        bool inLobby = UI.CurrentScreen() == "lobby";
        if (inLobby && !stageReady) { ApplyStage(); }

        if (inLobby) {
            retry -= dt;
            if (retry <= 0.0) { retry = 1.0; MakeMissing(); }
        }

        int size = Lobby.PartySize();
        if (size != laidOutFor) { Layout(size); }
        for (int i = 0; i < Slots; i++) {
            Node3D c = chars[i];
            if (c == null) { continue; }
            Mesh3D m = c.GetComponent<Mesh3D>();
            bool show = inLobby && i < size;
            if (m != null) { m.Visible = show; }
            if (show) { AnimStates.Locomotion(c, idleSpeed, true, false, false, 0.0); }
        }
    }

    // reads Stages/Default.toml once: the party's spot, the camera distance, and the terrain (if there is one)
    private void ApplyStage() {
        stageReady = true;
        StageData d = Assets.LoadDataObject<StageData>("Default");
        if (d == null) { return; }
        Session.Stage = Vector3{d.SpotX, d.SpotY, d.SpotZ};
        Session.StageCamDist = d.CameraDistance;
        spacing = d.Spacing;
        if (d.Terrain == "") { return; }
        Node3D terrain = Scene.InstantiatePrefab(d.Terrain, "LobbyTerrain", Vector3{d.TerrainX, d.TerrainY, d.TerrainZ}, Vector3{0.0, d.TerrainYaw, 0.0});
        if (terrain == null) {
            Debug.Warn("LobbyStage: could not load the terrain " + d.Terrain + " (keeping the flat stage)");
            return;
        }
        Node3D flat = Scene.Find("Stage");
        if (flat != null) {
            Mesh3D flatMesh = flat.GetComponent<Mesh3D>();
            if (flatMesh != null) { flatMesh.Visible = false; }
        }
    }

    // where slot i stands when `size` party members are shown: a row centred on the stage spot
    private Vector3 SlotPosition(int i, int size) {
        int shown = size;
        if (shown < 1) { shown = 1; }
        return Session.Stage + Vector3{(i - (shown - 1) * 0.5) * spacing, 0.0, 0.0};
    }

    // moves the existing characters to the centred row of the current party size
    private void Layout(int size) {
        laidOutFor = size;
        for (int i = 0; i < Slots; i++) {
            Node3D c = chars[i];
            if (c == null) { continue; }
            c.Transform.Position = SlotPosition(i, size);
        }
    }

    // creates any display character that does not exist yet
    private void MakeMissing() {
        int size = Lobby.PartySize();
        for (int i = 0; i < Slots; i++) {
            if (made[i]) { continue; }
            Node3D c = Match.SpawnDisplay($"LobbySlot{i}", SlotPosition(i, size), faceYaw);
            if (c != null) {
                chars[i] = c;
                made[i] = true;
            }
        }
    }
}
