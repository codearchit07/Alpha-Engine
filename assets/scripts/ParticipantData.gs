package AlphaGame;

import AlphaEngine;

// ParticipantData - one player slot of the match (assets/Participants/<Name>.toml; replaces game.data "participants").
// The file name is the node name. Whether it is the local human or a bot is its CHARACTER's Controller.
// The AI fields override the old game config for this participant; 0 = use the default.
[AssetPackets("Participants/")]
public class ParticipantData : DataObject {
    [Export] public int Order = 0;
    [Export] public int Team = 0;
    [Export] public string Character = "";   // a CharacterData id
    [Export] public Vector3 Pos = Vector3{0.0, 0.0, 0.0};
    [Export] public float Yaw = 0.0;   // degrees
    [Export] public int Hp = -1;   // -1 = the character's
    [Export] public string Vest = "";     // "" = the character's vest, "None" = none, else an Armors/<name>.toml
    [Export] public string Helmet = "";   // the same for the helmet
    [Export] public bool Enabled = true;
    [Export] public float DetectionRange = 0.0;
    [Export] public float AttackRange = 0.0;
    [Export] public float ChaseSpeed = 0.0;
    [Export] public float PatrolSpeed = 0.0;
    [Export] public float PatrolRadius = 0.0;
    [Export] public float AttackCooldown = 0.0;
    [Export] public int AttackDamage = 0;
}
