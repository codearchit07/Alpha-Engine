package AlphaGame;

import AlphaEngine;

// SceneData - a scene of the game (assets/Scenes/<Name>.toml; replaces scenes.json). Scenes.Load / LoadAsync switch to it.
// File: the scene file (res:// path). Screen: the UI screen shown when it is ready ("lobby" / "home" / "settings"). (The first scene is engine_config.toml [Main] Scene.)
[AssetPackets("Scenes/")]
public class SceneData : DataObject {
    [Export] public int Order = 0;
    [Export] public string File = "";
    [Export] public string Screen = "";
}
