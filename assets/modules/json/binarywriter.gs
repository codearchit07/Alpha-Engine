package json;

import json;

public class JsonBinaryWriter {

    private byte[] data;
    private int Count;
    private static byte VERSION = 1;
    private static byte FLAGS = 0;

    public JsonBinaryWriter() {
        this.data = new byte[64];
        this.Count = 0;
    }
    private void WriteHeader() {

    // Magic: GJSO
    this.WriteByte((byte)0x47); // G
    this.WriteByte((byte)0x4A); // J
    this.WriteByte((byte)0x53); // S
    this.WriteByte((byte)0x4F); // O

    // GJSON version
    this.WriteByte((byte)1);

    // Flags
    this.WriteByte((byte)0);
}
    
    public void Write(JsonValue value) {
        this.WriteHeader();
        this.WriteValue(value);
    }

    private void Ensure(int amount) {
        int required = this.Count + amount;

        if (required <= this.data.Length()) {
            return;
        }

        int newCapacity = this.data.Length() * 2;

        if (newCapacity < required) {
            newCapacity = required;
        }

        byte[] next = new byte[newCapacity];

        for (int i in 0..this.Count) {
            next[i] = this.data[i];
        }

        this.data = next;
    }

    public void WriteByte(byte value) {
        this.Ensure(1);
        this.data[this.Count] = value;
        this.Count++;
    }

    public byte[] ToArray() {
        byte[] result = new byte[this.Count];

        for (int i in 0..this.Count) {
            result[i] = this.data[i];
        }

        return result;
    }

    public void WriteUInt32(int value) {
        this.WriteByte((byte)(value & 0xFF));
        this.WriteByte((byte)((value >> 8) & 0xFF));
        this.WriteByte((byte)((value >> 16) & 0xFF));
        this.WriteByte((byte)((value >> 24) & 0xFF));
    }

    // ========================================================
    // String
    //
    // Format:
    //
    //   uint32 character count
    //   UTF-16BE bytes
    //
    // String.length() is the number of UTF-16 code units.
    // String.encode("utf16") returns:
    //
    //   [high][low][high][low]...
    // ========================================================

    public void WriteString(String value) {

        int length = value.Length();

        this.WriteUInt32(length);

        byte[] bytes = value.encode("utf16");

        for (int i in 0..bytes.Length()) {
            this.WriteByte(bytes[i]);
        }
    }
    
    private void WriteDouble(double value) {
        long bits = (long)value;

        for (int i in 0..8) {
            this.WriteByte((byte)((bits >> (i * 8)) & 0xFF));
        }
    }

    // ========================================================
    // JsonValue
    // ========================================================

    public void WriteValue(JsonValue value) {

        int type = value.GetType();

        // NULL
        if (type == 0) {
            this.WriteByte((byte)0);
            return;
        }

        // BOOL
        if (type == 1) {
            this.WriteByte((byte)1);

            if (value.AsBool()) {
                this.WriteByte((byte)1);
            } else {
                this.WriteByte((byte)0);
            }

            return;
        }

        // NUMBER
        if (type == 2) {
            this.WriteByte((byte)2);

            // TODO:
            this.WriteDouble(value.AsNumber());

            return;
        }

        // STRING
        if (type == 3) {
            this.WriteByte((byte)3);
            this.WriteString(value.AsString());
            return;
        }

        // ARRAY
        if (type == 4) {
            this.WriteByte((byte)4);

            int length = value.Length();
            this.WriteUInt32(length);

            for (int i in 0..length) {
                this.WriteValue(value.GetArray(i));
            }

            return;
        }

        // OBJECT
        if (type == 5) {
            this.WriteByte((byte)5);

            int length = value.Length();
            this.WriteUInt32(length);

            for (int i in 0..length) {

                String key = value.ObjectKeyAt(i);
                JsonValue item = value.ObjectValueAt(i);

                this.WriteString(key);
                this.WriteValue(item);
            }

            return;
        }

        throw new JsonParseError(
            "Invalid JsonValue type"
        );
    }
}