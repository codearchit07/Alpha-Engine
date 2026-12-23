package AlphaGame;

import AlphaEngine;

// RigData - an animation rig, a DataObject (assets/Rigs/<Name>.toml; replaces animation.json). The engine reads the nested
// [[clips]] / [[layers]] / [states] tables itself (AnimData); scripts get the simple fields.
[AssetPackets("Rigs/")]
public class RigData : DataObject {
    [Export] public int Order = 0;
    [Export("default")] public bool IsDefault = false;     // the rig a character gets when its template names none
}
