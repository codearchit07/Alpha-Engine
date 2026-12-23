package AlphaGame;

import AlphaEngine;

// =============================================================================
// Scenes.gs - the scenes of the game. A helper class (never attached). Replaces scenes.json: every scene is a DataObject
// (Scenes/<Name>.toml, SceneData). A scene = an <AlphaScene> file + the <Script> elements inside it.
//     Scenes.LoadAsync("World", SceneMode.Single);    // step by step; replaces the loaded scene
//     Scenes.Load("Lobby", SceneMode.Added);          // in one frame; loads ON TOP of what is there
// Load: the whole load in one frame (a one-frame hitch). LoadAsync: one step per frame. The engine draws no loading UI: Loading.gs
// (a persistent overlay canvas, ui/loading.xml) shows the progress.
// Both return an operation id for SceneManager.Progress(op) / IsDone(op), or 0 if the scene is unknown.
// =============================================================================
public class Scenes {
    public static int Load(string name, SceneMode mode) {
        return Request(name, mode, false);
    }

    public static int LoadAsync(string name, SceneMode mode) {
        return Request(name, mode, true);
    }

    private static int Request(string name, SceneMode mode, bool async) {
        SceneData d = Assets.LoadDataObject<SceneData>(name);
        if (d == null || d.File == "") {
            Debug.Error($"Scenes: unknown scene '{name}' (assets/Scenes/{name}.toml)");
            return 0;
        }
        return SceneManager.LoadFile(d.File, d.Screen, name, mode, async);
    }
}
