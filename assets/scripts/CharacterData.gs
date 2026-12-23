package AlphaGame;

import AlphaEngine;

// CharacterData - a reusable character (assets/Characters/<Id>.toml): which prefab it is, its hit shapes, its movement / AI numbers.
// Prefab: the character's prefab (prefabs/Player.prefab.xml ...): Match.gs instantiates it for each participant using this character.
// Controller says what that prefab is: "local" (the human on this device), "ai" (a bot). Hit shapes are fractions of the
// prefab's Height (0 = no shape).
[AssetPackets("Characters/")]
public class CharacterData : DataObject {
    [Export] public int Order = 0;
    [Export] public string Prefab = "";
    [Export] public string Controller = "ai";
    [Export] public string DisplayPrefab = "";   // the non-playing copy of this character (the lobby party); "" = none
    [Export] public int Hp = 0;
    [Export] public string Vest = "Vest_L1";     // the armor every character wears by default (Armors/<name>.toml; "" or "None" = none) ...
    [Export] public string Helmet = "Helmet_L1"; // ... a vest and a helmet
    // movement + AI tunables (they were the old game config); PlayerMover.gs / Enemy.gs read them on Awake
    [Export] public float WalkSpeed = 4.5;
    [Export] public float SprintSpeed = 8.0;
    [Export] public float JumpForce = 7.5;
    [Export] public float Acceleration = 0.20;
    [Export] public float CoyoteTime = 0.10;
    [Export] public float JumpBuffer = 0.12;
    [Export] public float UnstickRadius = 6.0;
    [Export] public bool DebugPhysics = false;
    [Export] public float DetectionRange = 12.0;
    [Export] public float AttackRange = 12.0;    // a bot: the distance it likes to fight from (it closes in beyond it and backs off inside half of it)
    [Export] public float ChaseSpeed = 2.8;
    [Export] public float PatrolSpeed = 1.4;
    [Export] public float PatrolRadius = 5.0;
    [Export] public int AttackDamage = 20;
    [Export] public float AttackCooldown = 1.2;
    [Export] public float TurnSpeed = 220.0;      // degrees per second a bot can turn (it only moves the way it faces)
    // a bot's gun and tactics (Enemy.gs); AttackDamage is the damage of ONE of its bullets, AttackCooldown the pause between two bursts
    [Export] public string Weapon = "Rifle";     // the WeaponData it carries: rate of fire, magazine, reload time, range, sound
    [Export] public float RunSpeed = 5.0;        // m/s: closing in on a target and running to cover
    [Export] public float AimSpreadDeg = 3.5;    // the cone its shots scatter in once its aim has settled (degrees; wider at first, while moving, far away); smaller = a better shot
    [Export] public int BurstShots = 3;          // rounds per burst
    [Export] public float ReactionTime = 0.7;    // seconds between spotting a target and the first shot (randomised +-30 %)
    [Export] public float CoverHealth = 0.4;     // below this share of its health (0..1) it runs for cover; 0 = never because of health
    [Export] public float CoverTime = 3.0;       // seconds it stays hidden (it reloads there)
    [Export] public float RespawnDelay = 3.0;    // seconds from elimination to coming back at the team's spawn point (the player and the bots)
    [Export] public float CoverRadius = 9.0;     // how far from itself it looks for a hiding spot
}
