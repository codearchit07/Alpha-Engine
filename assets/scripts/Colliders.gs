package AlphaGame;

import AlphaEngine;

// Colliders - switches every collider of a character on or off: its root capsule and all the hit-boxes on its bones.
// A character that is eliminated catches no more shots and blocks no one (the shot passes through to whatever stands behind it);
// it gets them back when it respawns.
public class Colliders {
    public static void Set(Node3D node, bool enabled) { Walk(node, enabled, 0); }

    private static void Walk(Node3D node, bool enabled, int depth) {
        if (node == null || depth > 16) { return; }
        Collision3D col = node.GetComponent<Collision3D>();
        if (col != null) { col.SetEnabled(enabled); }
        int n = node.ChildCount();
        for (int i = 0; i < n; i++) { Walk(node.Child(i), enabled, depth + 1); }
    }
}
