package AlphaEngine;
// How Scenes.Load / LoadAsync treat what is already loaded (same numbers as the engine's SceneManager::Mode).
public enum SceneMode {
    Single = 0,     // replace everything: the loaded scene(s) are unloaded first, their scripts destroyed
    Added = 1       // load on top: nothing is unloaded (node names must not collide - Scene.Find returns the first)
}
