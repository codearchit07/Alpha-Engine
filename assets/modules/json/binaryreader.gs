package json;

import json;

public class JsonBinaryReader {

private byte[] data;
private int Position;
private int version;
private int flags;

// ========================================================
// Constructor
// ========================================================

public JsonBinaryReader(byte[] data) {
    this.data = data;
    this.Position = 0;
}

/*
private void readHeader() {

    int g = this.readByte() & 0xFF;
    int j = this.readByte() & 0xFF;
    int s = this.readByte() & 0xFF;
    int o = this.readByte() & 0xFF;

    if (g != 0x47 ||
        j != 0x4A ||
        s != 0x53 ||
        o != 0x4F) {

        throw new JsonParseError(
            "Invalid GJSON binary header"
        );
    }

    this.version = this.readByte() & 0xFF;
    this.flags = this.readByte() & 0xFF;

    if (this.version != 1) {
        throw new JsonParseError(
            "Unsupported GJSON version"
        );
    }
}
*/

private void ReadHeader() {

    int g = this.ReadByte() & 0xFF;
    int j = this.ReadByte() & 0xFF;
    int s = this.ReadByte() & 0xFF;
    int o = this.ReadByte() & 0xFF;

    int v = this.ReadByte() & 0xFF;
    int f = this.ReadByte() & 0xFF;

    if (g != 0x47 ||
        j != 0x4A ||
        s != 0x53 ||
        o != 0x4F) {

        throw new JsonParseError(
            "Invalid GJSON binary header"
        );
    }

    this.version = v;
    this.flags = f;

    if (this.version != 1) {
        throw new JsonParseError(
            "Unsupported GJSON version"
        );
    }
}

public JsonValue Read() {
    this.ReadHeader();
    return this.ReadValue();
}
// ========================================================
// Read byte
// ========================================================

public byte ReadByte() {

    if (this.Position >= this.data.Length()) {
        throw new JsonParseError(
            "Unexpected end of binary JSON"
        );
    }

    byte value = this.data[this.Position];

    this.Position++;

    return value;
}

// ========================================================
// Read UInt32
//
// Little-endian
// ========================================================

public int ReadUInt32() {

    int b0 = this.ReadByte() & 0xFF;
    int b1 = this.ReadByte() & 0xFF;
    int b2 = this.ReadByte() & 0xFF;
    int b3 = this.ReadByte() & 0xFF;

    return
        b0 |
        (b1 << 8) |
        (b2 << 16) |
        (b3 << 24);
}

// ========================================================
// Read String
//
// Format:
//
//   uint32 character count
//   UTF-16BE bytes
// ========================================================

private double ReadDouble() {
    long bits = 0;

    for (int i in 0..8) {
        long b = (long)(this.ReadByte() & 0xFF);
        bits = bits | (b << (i * 8));
    }

    return (double)bits;
}

public String ReadString() {

    int length = this.ReadUInt32();

    if (length < 0) {
        throw new JsonParseError(
            "Invalid binary JSON string length"
        );
    }

    int byteCount = length * 2;

    if (this.Position + byteCount > this.data.Length()) {
        throw new JsonParseError(
            "Unexpected end of binary JSON string"
        );
    }

    byte[] bytes = new byte[byteCount];

    for (int i in 0..byteCount) {
        bytes[i] = this.ReadByte();
    }

    // Was String::decode(bytes, "utf16") — System.String has been
    // removed (see CHANGES_this_session.md: strings are a primitive
    // Value now, not a boxed class). UTF16 big-endian byte pairs,
    // low byte only — matches this codebase's own documented scope
    // (ASCII/Latin-1-range text only, no surrogate pairs).
    cstring result = "";
    for (int i in 0..length) {
        result = result + (char)bytes[i * 2 + 1];
    }
    return result;
}

// ========================================================
// Read JsonValue
// ========================================================

public JsonValue ReadValue() {

    int type = this.ReadByte() & 0xFF;

    // ----------------------------------------------------
    // NULL
    // ----------------------------------------------------

    if (type == 0) {
        return JsonValue::createJsonNull();
    }

    // ----------------------------------------------------
    // BOOL
    // ----------------------------------------------------

    if (type == 1) {

        byte raw = this.ReadByte();

        if (raw == 0) {
            return JsonValue::createJsonBool(false);
        }

        if (raw == 1) {
            return JsonValue::createJsonBool(true);
        }

        throw new JsonParseError(
            "Invalid binary JSON boolean"
        );
    }

    // ----------------------------------------------------
    // NUMBER
    // ----------------------------------------------------

    if (type == 2) {

        double value = this.ReadDouble();

        return JsonValue::createJsonNumber(value);
    }

    // ----------------------------------------------------
    // STRING
    // ----------------------------------------------------

    if (type == 3) {

        String value = this.ReadString();

        return JsonValue::createJsonString(value);
    }

    // ----------------------------------------------------
    // ARRAY
    // ----------------------------------------------------

    if (type == 4) {

        int count = this.ReadUInt32();

        if (count < 0) {
            throw new JsonParseError(
                "Invalid binary JSON array length"
            );
        }

        JsonValue array =
            JsonValue::createJsonArray();

        for (int i in 0..count) {
            array.AddArray(
                this.ReadValue()
            );
        }

        return array;
    }

    // ----------------------------------------------------
    // OBJECT
    // ----------------------------------------------------

    if (type == 5) {

        int count = this.ReadUInt32();

        if (count < 0) {
            throw new JsonParseError(
                "Invalid binary JSON object length"
            );
        }

        JsonValue object =
            JsonValue::createJsonObject();

        for (int i in 0..count) {

            String key =
                this.ReadString();

            JsonValue value =
                this.ReadValue();

            object.PutObject(
                key,
                value
            );
        }

        return object;
    }

    // ----------------------------------------------------
    // Invalid type
    // ----------------------------------------------------

    throw new JsonParseError(
        "Invalid binary JSON type"
    );
}

}