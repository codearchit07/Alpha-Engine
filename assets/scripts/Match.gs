package AlphaGame;

import AlphaEngine;
import lang;

// =============================================================================
// Match.gs - the match: WHO plays and how each one is created. A helper class (never attached).
//   * The players are DataObjects: Participants/<Name>.toml (ParticipantData), Characters/<Id>.toml (CharacterData),
//     Teams/<Name>.toml (TeamData), Matches/Default.toml (MatchSetup). Add a file to add a participant.
//   * A character is a PREFAB (prefabs/Player.prefab.xml, Enemy.prefab.xml ...): its mesh, capsule, camera and scripts are the
//     prefab's. A participant is just an instance of it, like Unity's Instantiate(prefab).
//   * MatchSpawner.gs (on the played scene's <NodeObject>) calls Match.Start() once the scene is loaded: the local player first (so the camera
//     finds it), then everybody else.
//   * Friend / foe is decided by TEAM (Roles.gs).
//   * Match.SpawnDisplay() makes a non-playing copy of the local character (the lobby party, LobbyStage.gs).
// =============================================================================
public class Match {
    private static Dictionary<string, ParticipantData> byNode = new Dictionary<string, ParticipantData>();   // node name -> participant

    // The participant a node was spawned from (null if it is not part of the match).
    public static ParticipantData ParticipantOf(Node3D node) {
        if (node == null) { return null; }
        return byNode.GetOrDefault(node.Name, null);
    }

    // The character data of a spawned node (null if it is not part of the match).
    public static CharacterData CharacterOf(Node3D node) {
        ParticipantData p = ParticipantOf(node);
        if (p == null) { return null; }
        return Assets.LoadDataObject<CharacterData>(p.Character);
    }

    // Instantiates every enabled participant. Returns how many were spawned.
    public static int Start() {
        byNode.Clear();
        int count = Assets.DataObjectCount<ParticipantData>();
        int spawned = 0;
        for (int pass = 0; pass < 2; pass++) {                       // pass 0: the local player, pass 1: everybody else
            for (int i = 0; i < count; i++) {
                string file = Assets.DataObjectName<ParticipantData>(i);
                ParticipantData p = Assets.LoadDataObject<ParticipantData>(file);
                if (p == null || !p.Enabled) { continue; }
                CharacterData cd = Assets.LoadDataObject<CharacterData>(p.Character);
                if (cd == null) { Debug.Error($"participant '{p.AssetName}': unknown character '{p.Character}'"); continue; }
                bool local = cd.Controller == "local";
                if (local != (pass == 0)) { continue; }
                if (Spawn(p, cd) != null) { spawned++; }
            }
        }
        Debug.Log($"match started: {spawned} participants spawned");
        return spawned;
    }

    // Where a participant starts (and comes back after an elimination): its team's spawn point (Teams/<n>.toml SpawnPos) + its own Pos offset.
    public static Vector3 SpawnPosition(ParticipantData p) {
        int n = Assets.DataObjectCount<TeamData>();
        for (int i = 0; i < n; i++) {
            TeamData t = Assets.LoadDataObject<TeamData>(Assets.DataObjectName<TeamData>(i));
            if (t != null && t.Id == p.Team) { return t.SpawnPos + p.Pos; }
        }
        return p.Pos;
    }

    // Instantiates ONE participant now (Start() uses it; a lobby / network layer can add players at run time).
    public static Node3D Spawn(ParticipantData p, CharacterData cd) {
        if (cd.Controller == "local" && Scene.HasPlayer()) {
            Debug.Warn($"second local player '{p.AssetName}' ignored (only one local participant is supported)");
            return null;
        }
        string path = cd.GetResource("Prefab");
        if (path == "") { Debug.Error($"character '{cd.AssetName}' has no Prefab"); return null; }
        // The participant is registered BEFORE the prefab is instantiated: the character's scripts (PlayerMover.gs, Enemy.gs) read their data
        // - speeds, jump, health - with Match.CharacterOf(node) in Awake, which runs inside InstantiatePrefab. Registered after it, that
        // lookup found nothing and every character ran on the scripts' built-in defaults (walk 4.5, sprint 8.0, jump 7.5) whatever the
        // Characters/<id>.toml said.
        byNode.Put(p.AssetName, p);
        Node3D n = Scene.InstantiatePrefab(path, p.AssetName, SpawnPosition(p), Vector3{0.0, p.Yaw, 0.0});
        if (n == null) { Debug.Error($"could not instantiate '{path}' for '{p.AssetName}'"); return null; }
        Character3D c = n.GetComponent<Character3D>();
        if (c == null) { Debug.Error($"prefab '{path}' has no Character3D root"); return n; }
        c.Team = p.Team;
        c.Health = p.Hp > 0 ? p.Hp : cd.Hp;
        return n;
    }

    // A non-playing copy of the LOCAL player's character: no controller, never an enemy, not part of the match.
    public static Node3D SpawnDisplay(string name, Vector3 pos, float yaw) {
        ParticipantData lp = LocalParticipant();
        if (lp == null) { return null; }
        CharacterData cd = Assets.LoadDataObject<CharacterData>(lp.Character);
        if (cd == null) { return null; }
        string path = cd.GetResource("DisplayPrefab");
        if (path == "") { return null; }
        Node3D n = Scene.InstantiatePrefab(path, name, pos, Vector3{0.0, yaw, 0.0});
        if (n == null) { return null; }
        Character3D c = n.GetComponent<Character3D>();
        if (c != null) { c.Team = lp.Team; }                       // never hostile to the player
        return n;
    }

    // The first enabled participant whose character is the local human (null if there is none).
    public static ParticipantData LocalParticipant() {
        int count = Assets.DataObjectCount<ParticipantData>();
        for (int i = 0; i < count; i++) {
            ParticipantData p = Assets.LoadDataObject<ParticipantData>(Assets.DataObjectName<ParticipantData>(i));
            if (p == null || !p.Enabled) { continue; }
            CharacterData cd = Assets.LoadDataObject<CharacterData>(p.Character);
            if (cd != null && cd.Controller == "local") { return p; }
        }
        return null;
    }
}
