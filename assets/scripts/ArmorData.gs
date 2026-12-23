package AlphaGame;

import AlphaEngine;

// ArmorData - one piece of armor (assets/Armors/<Name>.toml). A character wears at most one Vest and one Helmet (CharacterData.Vest / Helmet, a
// participant may override them): a hit first goes through the vest or the helmet, which takes a share of its damage until its durability is used up.
[AssetPackets("Armors/")]
public class ArmorData : DataObject {
    [Export] public string Slot = "Vest";             // "Vest" or "Helmet"
    [Export] public string Label = "Vest";
    [Export] public bool CoversBody = true;           // takes body hits ...
    [Export] public bool CoversHead = false;          // ... and / or head hits (a headshot)
    [Export] public float Absorb = 0.4;               // the share (0..1) of a hit's damage the armor takes; the rest goes through to the health
    [Export] public float Durability = 100.0;         // how much damage the armor can take before it breaks (a broken piece protects nothing)
    [Export] public float DurabilityLoss = 1.0;       // durability lost per point of damage absorbed (2 = it wears twice as fast)
    [Export] public int Price = 0;                    // the store price (0 = not sold)
}
