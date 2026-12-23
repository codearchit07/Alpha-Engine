package AlphaGame;

import AlphaEngine;
import lang;

// =============================================================================
// Roles.gs — who is a friend and who is an enemy. A HELPER script (plain class; compiled with the other scripts, never attached).
// The engine only stores each character's Team and what drives it (Character3D.Team / IsPlayer / IsAI); the rule
// "same team = friend, different team = foe, team 0 = hostile to everybody" is HERE, so changing it (free-for-all,
// co-op, ...) is a script edit. Enemy = a non-player character hostile to the local player's team.
//     for (Node3D e in Roles.Enemies()) { ... }      // the live list, rebuilt at most every RefreshSeconds (or when nodes change)
// =============================================================================
public class Roles {
    private static List<Node3D> enemies = new List<Node3D>();   // import lang;
    private static float builtAt = -100.0;
    private static int builtNodes = -1;
    private static int builtGeneration = -1;               // SceneManager.Generation() the list was built in
    public static float RefreshSeconds = 0.25;     // the enemy list is rebuilt at most this often (or when nodes are added / removed)

    public static bool Hostile(int teamA, int teamB) {
        return teamA == 0 || teamB == 0 || teamA != teamB;
    }

    public static int LocalTeam() {
        Node3D p = Scene.Player();
        if (p == null) { return 0; }                // no local player yet: team 0 = hostile to all
        Character3D pc = p.GetComponent<Character3D>();
        if (pc == null) { return 0; }
        return pc.Team;
    }

    public static bool IsEnemy(Character3D c) {
        if (c == null || c.IsPlayer) { return false; }
        return Hostile(c.Team, LocalTeam());
    }

    private static void Rebuild() {
        enemies.Clear();
        int local = LocalTeam();
        int n = Scene.NodeCount();
        builtNodes = n;
        builtGeneration = SceneManager.Generation();
        builtAt = Time.Now();
        for (int i = 0; i < n; i++) {
            Node3D e = Scene.NodeAt(i);
            if (e == null) { continue; }
            Character3D c = e.GetComponent<Character3D>();
            if (c == null || c.IsPlayer) { continue; }
            if (!Hostile(c.Team, local)) { continue; }
            enemies.Add(e);
        }
    }

    private static void EnsureFresh() {
        // a scene was loaded / unloaded since the list was built: its nodes are gone, rebuild at once
        if (SceneManager.Generation() != builtGeneration || Scene.NodeCount() != builtNodes || Time.Now() - builtAt > RefreshSeconds) { Rebuild(); }
    }

    // the enemies (characters hostile to the local team); callers skip dead ones (Health <= 0).
    // The list is shared: iterate it, do not keep it past the frame (a scene change rebuilds it).
    public static List<Node3D> Enemies() { EnsureFresh(); return enemies; }
}
