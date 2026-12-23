package AlphaGame;

import AlphaEngine;

// MatchSetup - the rules of a match (assets/Matches/<Name>.toml; replaces game.data "match"). Match.gs uses "Default".
[AssetPackets("Matches/")]
public class MatchSetup : DataObject {
    [Export] public int Order = 0;
    [Export] public string Mode = "deathmatch";
    [Export] public bool FriendlyFire = false;
}
