package AlphaGame;

import AlphaEngine;

// =============================================================================
// EnemyWeapon.gs - puts a bot's gun in its hand.
// Attached to the "EnemyHand" NodeObject of prefabs/Enemy.prefab.xml (a node on the bone mixamorig:RightHand). It instantiates the weapon prefab of
// the bot's CharacterData.Weapon (WeaponData.WeaponPrefab) under the hand and tells Enemy.gs where the model's Muzzle node is, so a shot's beam
// starts at the barrel. The numbers of the gun (rate of fire, magazine ...) are read by Enemy.gs itself.
// =============================================================================
public class EnemyWeapon : NodeScript {
    public void Start() {
        Node3D owner = Node.Parent();
        if (owner == null) { return; }
        Enemy brain = owner.GetComponent<Enemy>();
        if (brain == null) { return; }
        WeaponData d = Assets.LoadDataObject<WeaponData>(brain.WeaponName());
        if (d == null) { return; }
        string path = d.GetResource("WeaponPrefab");
        if (path == "") { return; }
        Node3D model = Scene.InstantiateChild(path, d.AssetName + "Model", Node);
        if (model == null) {
            Debug.Warn("EnemyWeapon: could not instantiate " + path);
            return;
        }
        brain.SetMuzzle(FindByName(model, "Muzzle", 0));
    }

    // the descendant of `node` with this name (the Muzzle is an empty node inside the weapon prefab)
    private Node3D FindByName(Node3D node, string name, int depth) {
        if (node == null || depth > 6) { return null; }
        if (node.Name == name) { return node; }
        int n = node.ChildCount();
        for (int i = 0; i < n; i++) {
            Node3D hit = FindByName(node.Child(i), name, depth + 1);
            if (hit != null) { return hit; }
        }
        return null;
    }
}
