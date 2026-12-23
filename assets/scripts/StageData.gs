package AlphaGame;

import AlphaEngine;

// StageData - what the lobby stands on (assets/Stages/<Name>.toml; LobbyStage.gs loads "Default").
// Terrain is a prefab (a StaticBody3D holding your .glb, see prefabs/LobbyTerrain.prefab.xml). "" = no terrain: the flat built-in stage of
// Levels/Lobby.xml is used.
[AssetPackets("Stages/")]
public class StageData : DataObject {
    [Export] public int Order = 0;
    [Export] public string Terrain = "";        // e.g. "res://prefabs/LobbyTerrain.prefab.xml"
    [Export] public float TerrainX = 0.0;       // where the terrain prefab is placed (its own transform is relative to this)
    [Export] public float TerrainY = 0.0;
    [Export] public float TerrainZ = 0.0;
    [Export] public float TerrainYaw = 0.0;     // degrees
    [Export] public float SpotX = 0.0;          // the centre of the line of party characters: stand them ON the terrain (its surface height)
    [Export] public float SpotY = 0.0;
    [Export] public float SpotZ = 0.0;
    [Export] public float CameraDistance = 4.2; // metres from the line of characters to the camera
    [Export] public float Spacing = 1.5;        // metres between two characters
}
