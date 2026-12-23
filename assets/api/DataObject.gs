package AlphaEngine;
// Unity's ScriptableObject: a data asset (assets/<AssetPackets dir>/<Name>.toml) turned into a script object.
//   [AssetPackets("Weapons/")]
//   public class WeaponData : DataObject { [Export] public string WeaponName; [Export] public float Damage; void onLoad() {} }
//   WeaponData w = Assets.LoadDataObject<WeaponData>("Rifle");      // loaded once, then shared (like a ScriptableObject asset)
// Fields marked [Export] are filled from the file (missing keys keep the declared default). onLoad() runs after the fill, if defined.
// A NodeObject / Node3D field written as  Field = Resource("res://Models/X.xml")  holds the PREFAB: an inactive template node, loaded once.
// Spawn copies of it Unity-style:   Node3D bullet = Scene.InstantiateAt(data.WeaponPrefab, pos, rot); bullet.SetActive(true);
// (GetResource("Field") still returns the path text.)
public class DataObject {
    [Export("__asset")] public string AssetName = "";
    [Export("__resources")] private string resourceBlob = "";

    public string GetResource(string field) {
        string line = "";
        int n = resourceBlob.Length();
        for (int i = 0; i < n; i++) {
            string ch = resourceBlob.Substring(i, i + 1);
            if (ch != "\n") { line += ch; continue; }
            int eq = 0;
            for (int k = 0; k < line.Length(); k++) { if (line.Substring(k, k + 1) == "=") { eq = k; break; } }
            if (eq > 0 && line.Substring(0, eq) == field) { return line.Substring(eq + 1, line.Length()); }
            line = "";
        }
        return "";
    }
}
