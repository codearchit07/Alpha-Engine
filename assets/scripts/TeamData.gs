package AlphaGame;

import AlphaEngine;

// TeamData - a team (assets/Teams/<Name>.toml; replaces game.data "teams"). Colour: HUD / nameplates.
[AssetPackets("Teams/")]
public class TeamData : DataObject {
    [Export] public int Order = 0;
    [Export] public int Id = 0;   // the number Character3D.Team carries
    [Export] public string TeamName = "";
    [Export] public Vector3 SpawnPos = Vector3{0.0, 0.0, 0.0};   // where this team's members start and come back after an elimination (a participant's Pos is an offset from it)
    [Export] public Vector3 Color = Vector3{1.0, 1.0, 1.0};
}
