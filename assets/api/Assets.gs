package AlphaEngine;
public native class Assets {
    // Loads (once) the DataObject asset `name` of class T: res://<T's [AssetPackets] dir><name>.toml. null if the file is missing / invalid.
    [TypeArgs] public static native T LoadDataObject<T>(string name, cstring type);
    // The DataObject files of T's [AssetPackets] folder, in their `Order` (a number in the file; then by name).
    [TypeArgs] public static native int DataObjectCount<T>(cstring type);
    [TypeArgs] public static native cstring DataObjectName<T>(int index, cstring type);
}
