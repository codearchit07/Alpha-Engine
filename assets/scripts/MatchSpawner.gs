package AlphaGame;

import AlphaEngine;

// MatchSpawner.gs - the played scene's loader / spawner. It sits on the scene's <NodeObject alpha:name="MatchSpawner"> (World_Scene.xml),
// so the scene file itself says where the characters come from: when the scene wakes up, Match.Start() instantiates every
// participant (the local player first, so the camera finds it, then the rest).
public class MatchSpawner : NodeScript {
    public void Awake() {
        Match.Start();
        Session.SceneReady = true;          // the participants are spawned: the loading screen may go
    }
}
