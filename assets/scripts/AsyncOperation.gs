package AlphaGame;

import AlphaEngine;

// A scene load in progress. Scenes.LoadAsync(name, mode) returns the raw operation id; this wraps it:
//     AsyncOperation op = AsyncOperation.Load("World", SceneMode.Single);
//     ... every frame:  float p = op.Progress;      if (op.IsDone) { ... }
// (Single loads destroy the calling script too - read the result from a script that lives in the NEXT scene, or from a
//  helper's static field. The loading screen is Loading.gs; you do not have to poll.)
public class AsyncOperation {
    private int id = 0;

    public static AsyncOperation Load(string scene, SceneMode mode) {
        AsyncOperation op = new AsyncOperation();
        op.id = Scenes.LoadAsync(scene, mode);
        return op;
    }

    public int Id { get { return id; } }
    public bool IsValid { get { return id > 0; } }                         // false: the scene is not in assets/Scenes/
    public float Progress { get { return SceneManager.Progress(id); } }    // 0..1
    public bool IsDone { get { return SceneManager.IsDone(id); } }
}
