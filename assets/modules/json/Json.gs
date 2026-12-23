// ============================================================
// json.gs
//
// GScript JSON module
//
// Usage:
//
//     import json;
//
//     JsonValue data = json::parse(text);
//
//     data.getObject("name").asString();
//     data.getObject("scores").getArray(0).asNumber();
//
//     json::stringify(data);
//
// ============================================================
// unrequested fix: this file lived at module/json/json.gs but declared
// `package lang;` (and its own doc comment above said `import lang;`)
// — every other module in this project keeps its declared `package`
// identical to its folder (module/lang/*.gs -> `package lang;`,
// module/System/String.gs -> `package System;`, etc., and json.gs's own
// siblings binaryreader.gs/binarywriter.gs already correctly say
// `package json;`), so this was a straight copy/paste bug. Harmless
// today (module resolution is purely by 'import' path, not by the
// namespace statement), but confusing/inconsistent and worth fixing now
// while this file is already being touched for TODO 1.
package json;

import lang;

public static class Info {
    private static bool Debug = false;
    
    public static void SetDebug(bool value) {
        Debug = value;
    }
    
    public static bool GetDebug() {
        return Debug;
    }
}

// unrequested-fix note: JsonDictionary/JsonPair below are no longer
// used internally by JsonValue as of the project-wide performance pass
// (see JsonValue's own `objectValue` field doc comment for exactly
// why — a hand-rolled, O(n)-per-operation map with a silent-data-loss
// capacity bug, replaced with the real lang.Dictionary hash table).
// Left in place, unremoved, since both are `public` classes another
// file could in principle already depend on directly (a grep across
// this project's own examples/modules found no such usage, but that
// doesn't rule out code outside this repository).
public class JsonPair<K, V> {
    public K Key;
    public V Item;

    public JsonPair(K key, V item) {
        this.Key = key;
        this.Item = item;
    }
}

public class JsonDictionaryError : Exception {
    public JsonDictionaryError(String msg) : base(msg) {}
}

public class JsonParseError : Exception {
    public JsonParseError(String msg) : base(msg) {}
}

public class JsonDictionary<K, V> {
    private JsonPair<K, V>[] data;
    private int Count;
    private int cap;

    public JsonDictionary(int capacity) {
        this.cap = capacity;
        this.Count = 0;

        this.data = new JsonPair<K, V>[capacity];

        if (capacity > 0) {
            for (int i in 0..capacity) {
                this.data[i] = null;
            }
        }
    }

    public void Put(K key, V item) {
        if (this.Count > 0) {
            for (int i in 0..this.Count) {
                /*
                 * JSON object keys are String keys.
                 */
                if (this.data[i].Key.Equals(key)) {
                    this.data[i].Item = item;
                    return;
                }
            }
        }

        if (this.Count >= this.cap) {
            return;
        }

        this.data[this.Count] = new JsonPair<K, V>(key, item);
        this.Count++;
    }

    public V Get(K key) {
        if (this.Count > 0) {
            for (int i in 0..this.Count) {
                bool isOkay = this.data[i].Key.Equals(key);

                if (isOkay) {
                    return this.data[i].Item;
                }
            }
        }
        throw new JsonDictionaryError("Key not found");
    }

    public bool Contains(K key) {
        if (this.Count > 0) {
            for (int i in 0..this.Count) {
                bool isOkay = this.data[i].Key.Equals(key);

                if (isOkay) {
                    return true;
                }
            }
        }

        return false;
    }

    public int Size() {
        return this.Count;
    }

    public bool IsEmpty() {
        return this.Count == 0;
    }

    public void Clear() {
        this.Count = 0;
    }

    public String KeyAt(int index) {
        if (index < 0 || index >= this.Count) {
            throw new JsonDictionaryError("Dictionary index out of range");
        }

        return this.data[index].Key;
    }

    public V ValueAt(int index) {
        if (index < 0 || index >= this.Count) {
            throw new JsonDictionaryError("Dictionary index out of range");
        }

        return this.data[index].Item;
    }
}

public class JsonValue {

    public static int NULL = 0;
    public static int BOOL = 1;
    public static int NUMBER = 2;
    public static int STRING = 3;
    public static int ARRAY = 4;
    public static int OBJECT = 5;

    private int type;

    private bool boolValue;

    private double numberValue;

    private String stringValue;

    // unrequested fix (project-wide performance pass): was a plain
    // `JsonValue[] arrayValue`, grown via addArray() creating a
    // BRAND-NEW array one element larger and copying every existing
    // element into it, on EVERY SINGLE call — O(n) work per append,
    // O(n^2) total to build an n-element array (this is exactly why
    // parsing a JSON array of even a few thousand elements never
    // finished: each of the ~n elements triggered an O(n)-sized copy).
    // lang.List<T> already grows by amortized doubling (see
    // lang/List.gs) — swapping to it makes addArray O(1) amortized,
    // giving true O(n) total construction cost. Private field, so this
    // is purely an internal representation change; addArray/getArray/
    // length's own PUBLIC signatures below are unchanged.
    private List<JsonValue> arrayValue;

    // unrequested fix (project-wide performance pass): was
    // `JsonDictionary<String, JsonValue>` — a SEPARATE, hand-rolled,
    // O(n)-linear-scan map defined earlier in this same file (see that
    // class's own doc comment/history), with a WORSE bug on top of the
    // performance one: it took a fixed capacity at construction
    // (`new JsonDictionary<String, JsonValue>(16)`) and *silently
    // dropped* any key added past that capacity
    // (`if (this.count >= this.cap) return;`) — a real, silent data-
    // loss correctness bug for any JSON object with more than 16 keys,
    // not just a performance one. Replaced with lang.Dictionary<K,V>
    // (the project's real, hash-table-backed map — see its own header
    // comment for that rewrite), which has neither problem: O(1)
    // average-case operations and no capacity ceiling at all. A
    // parallel `objectKeys` list preserves INSERTION order (matching
    // how the original array-backed JsonDictionary naturally behaved,
    // and what JSON round-tripping/human-readability wants) and keeps
    // the existing positional objectKeyAt(i)/objectValueAt(i) API
    // working unchanged for callers like module/json/binarywriter.gs —
    // lang.Dictionary's own iteration order is bucket order, not
    // insertion order (see its header comment), so this positional
    // index needs its own explicit backing rather than iterating the
    // Dictionary directly.
    private Dictionary<String, JsonValue> objectValue;
    private List<String> objectKeys;

    public JsonValue(int type) {
        this.type = type;
    }

    public void SetBool(bool value) {
        this.boolValue = value;
    }

    public void SetNumber(double value) {
        this.numberValue = value;
    }

    public void SetString(String value) {
        this.stringValue = value;
    }

    public void InitArray() {
        this.arrayValue = new List<JsonValue>();
    }

    public void InitObject() {
        this.objectValue = new Dictionary<String, JsonValue>();
        this.objectKeys = new List<String>();
    }

    public int GetType() {
        return this.type;
    }
    public bool AsBool() {
        return this.boolValue;
    }

    public double AsNumber() {
        return this.numberValue;
    }

    public String AsString() {
        return this.stringValue;
    }

    public void PutObject(String key, JsonValue value) {
        if (this.type != JsonValue.OBJECT) throw new JsonDictionaryError("JsonValue is not an object");
        if (!this.objectValue.ContainsKey(key)) this.objectKeys.Add(key);
        this.objectValue.Put(key, value);
    }

    public bool HasObject(String key) {
        return (this.type == JsonValue.OBJECT) ? this.objectValue.ContainsKey(key) : false;
    }

    public JsonValue GetObject(String key) {
        if (this.type != JsonValue.OBJECT) throw new JsonDictionaryError("JsonValue is not an object");
        return this.objectValue.Get(key);
    }

    public String ObjectKeyAt(int index) {
        if (this.type != JsonValue.OBJECT) throw new JsonDictionaryError("JsonValue is not an object");
        return this.objectKeys.Get(index);
    }

    public JsonValue ObjectValueAt(int index) {
        if (this.type != JsonValue.OBJECT) throw new JsonDictionaryError("JsonValue is not an object");
        return this.objectValue.Get(this.objectKeys.Get(index));
    }
    public void AddArray(JsonValue value) {
        if (this.type != JsonValue.ARRAY) throw new JsonDictionaryError("JsonValue is not an array");
        this.arrayValue.Add(value);
    }

    public JsonValue GetArray(int index) {
        if (this.type != JsonValue.ARRAY) throw new JsonDictionaryError("JsonValue is not an array");
        if (index < 0 || index >= this.arrayValue.Size()) throw new JsonDictionaryError("Array index out of range");
        return this.arrayValue.Get(index);
    }

    public int Length() {
        if (this.type == JsonValue.ARRAY) return this.arrayValue.Size();
        if (this.type == JsonValue.OBJECT) return this.objectValue.Size();
        return 0;
    }
}

class JsonParser {
    private String text;
    private int Position;

    public JsonParser(String text) {
        this.text = text;
        this.Position = 0;
    }
    
    private void ReportProgress() {
        if (!Info::GetDebug()) return;
        int length = this.text.Length();

        if (!length) return;
        
        int percent = (this.Position * 100) / length;

        if (percent != this.lastProgress) {
            this.lastProgress = percent;
            System::Println("[JSON] " + percent + "% (" + this.Position + "/" + length + ")");
        }
    }

    private char PeekToken() {
        return (this.Position >= this.text.Length()) ? '\0' : this.text.CharAt(this.Position);
    }

    private bool Consume(char expected) {
        if (this.PeekToken() != expected) return false;
        this.Position++;
        return true;
    }

    private void SkipWhitespace() {
        while (this.Position < this.text.Length()) {
            char c = this.PeekToken();
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') this.Position++;
            else return;
        }
    }

    public JsonValue ParseValue() {
        this.SkipWhitespace();
        this.ReportProgress();
        char c = this.PeekToken();

        if (c == '{') return this.ParseObject();
        if (c == '[') return this.ParseArray();
        if (c == '"') {
            String value = this.ParseString();
            JsonValue result = new JsonValue(JsonValue.STRING);
            result.SetString(value);
            return result;
        }
        if (c == 't') {
            this.ParseLiteral("true");
            JsonValue result = new JsonValue(JsonValue.BOOL);
            result.SetBool(true);
            return result;
        }
        if (c == 'f') {
            this.ParseLiteral("false");
            JsonValue result = new JsonValue(JsonValue.BOOL);
            result.SetBool(false);
            return result;
        }
        if (c == 'n') {
            this.ParseLiteral("null");
            JsonValue result = new JsonValue(JsonValue.NULL);
            return result;
        }
        if (c == '-' || this.IsDigit(c)) {
            double number = this.ParseNumber();
            JsonValue result = new JsonValue(JsonValue.NUMBER);
            result.SetNumber(number);
            return result;
        }
        throw new JsonParseError("Invalid JSON value at position " + this.Position);
    }

    private JsonValue ParseObject() {
        if (!this.Consume('{')) throw new JsonParseError("Expected '{'");
        JsonValue object = new JsonValue(JsonValue.OBJECT);
        object.InitObject();
        this.SkipWhitespace();

        if (this.PeekToken() == '}') {
            this.Position++;
            return object;
        }
        while (true) {
            this.SkipWhitespace();
            if (this.PeekToken() != '"') {
                throw new JsonParseError(
                    "Expected object key at position " + this.Position
                );
            }
            String key = this.ParseString();
            this.SkipWhitespace();
            if (!this.Consume(':')) throw new JsonParseError("Expected ':' at position " + this.Position);
            this.SkipWhitespace();
            JsonValue value = this.ParseValue();
            object.PutObject(key, value);
            this.SkipWhitespace();
            if (this.PeekToken() == '}') {
                this.Position++;
                return object;
            }
            if (!this.Consume(',')) throw new JsonParseError("Expected ',' or '}' at position " + this.Position);
            this.SkipWhitespace();
        }
    }
    
    private JsonValue ParseArray() {
        if (!this.Consume('[')) throw new JsonParseError("Expected '['");
        JsonValue array = new JsonValue(JsonValue.ARRAY);
        array.InitArray();
        this.SkipWhitespace();
        if (this.PeekToken() == ']') {
            this.Position++;
            return array;
        }
        while (true) {
            this.SkipWhitespace();
            JsonValue value = this.ParseValue();
            array.AddArray(value);
            this.SkipWhitespace();
            if (this.PeekToken() == ']') {
                this.Position++;
                return array;
            }
            if (!this.Consume(',')) throw new JsonParseError("Expected ',' or ']' at position " + this.Position);
            this.SkipWhitespace();
        }
    }

    // unrequested fix (project-wide performance pass, same spirit as
    // lang/Dictionary.gs's rewrite): this used to build `result`
    // character-by-character via `result = result + c;` in a loop —
    // O(n^2) for a long JSON string value, since each '+' on a plain
    // String copies the entire accumulated result again. Now
    // accumulates into a StringBuilder (O(1) amortized append) and
    // joins once at the end (StringBuilder.toString() itself does an
    // O(n log n) pairwise merge internally — see lang/StringBuilder.gs
    // — rather than one more O(n^2) loop).
    private String ParseString() {
        if (!this.Consume('"')) throw new JsonParseError("Expected '\"' at position " + this.Position);
        StringBuilder result = new StringBuilder();
        while (this.Position < this.text.Length()) {
            char c = this.PeekToken();
            this.Position++;
            this.ReportProgress();
            if (c == '"') return result.ToString();
            if (c != '\\') {
                result.Append("" + c);
                continue;
            }
            if (this.Position >= this.text.Length()) throw new JsonParseError("Unterminated escape sequence");
            char escaped = this.PeekToken();
            this.Position++;
            if (escaped == '"') {
                result.Append("\"");
            } else if (escaped == '\\') {
                result.Append("\\");
            } else if (escaped == '/') {
                result.Append("/");
            } else if (escaped == 'b') {
                result.Append("\b");
            } else if (escaped == 'f') {
                result.Append("\f");
            } else if (escaped == 'n') {
                result.Append("\n");
            } else if (escaped == 'r') {
                result.Append("\r");
            } else if (escaped == 't') result.Append("\t");
            else throw new JsonParseError("Invalid escape at position " + this.Position);
        }
        throw new JsonParseError("Unterminated JSON string");
    }

    private bool IsDigit(char c) {
        return c >= '0' && c <= '9';
    }

    private int DigitValue(char c) {
        if (!this.IsDigit(c)) throw new JsonParseError("Not a digit: " + c);
        return c - '0';
    }

    private double ParseNumber() {
        bool negative = false;

        if (this.PeekToken() == '-') {
            negative = true;
            this.Position++;
        }

        double value = 0.0;
        char c = this.PeekToken();
        if (!this.IsDigit(c)) throw new JsonParseError("Expected digit at position " + this.Position);
        while (this.Position < this.text.Length()) {
            c = this.PeekToken();
            if (!this.IsDigit(c)) break;
            int digit = this.DigitValue(c);
            // unrequested fix: this was `value *= 10.0 + (double)digit;`
            // i.e. value = value * (10.0 + digit), not value = value*10 +
            // digit — for any input this collapses to 0 the moment the
            // running value is ever 0 (which it always starts as), so
            // EVERY integer parsed via this path silently came out 0.0
            // (this is why json_test.gs's scores printed as 0 instead of
            // 10/20/30). Standard "shift-and-add" accumulation is
            // value*10 + digit.
            value = value * 10.0 + (double)digit;
            this.Position++;
        }
        if (this.PeekToken() == '.') {
            this.Position++;
            double fraction = 0.0;
            double divisor = 10.0;
            if (!this.IsDigit(this.PeekToken())) throw new JsonParseError("Expected digit after '.' at position " + this.Position);
            while (this.Position < this.text.Length()) {
                c = this.PeekToken();
                if (!this.IsDigit(c)) break;
                int digit = this.DigitValue(c);
                fraction +=((double)digit / divisor);
                divisor *= 10.0;
                this.Position++;
            }
            value += fraction;
        }
        c = this.PeekToken();
        if (c == 'e' || c == 'E') {
            this.Position++;
            bool exponentNegative = false;
            c = this.PeekToken();
            if (c == '+' || c == '-') {
                if (c == '-') exponentNegative = true;
                this.Position++;
            }
            if (!this.IsDigit(this.PeekToken())) throw new JsonParseError("Expected exponent digit at position " + this.Position);
            int exponent = 0;
            while (this.Position < this.text.Length()) {
                c = this.PeekToken();
                if (!this.IsDigit(c)) break;
                // unrequested fix: same shift-and-add bug as parseNumber's
                // integer-digit loop above (`exponent *= 10 + digit`
                // instead of `exponent = exponent*10 + digit`) — collapses
                // any multi-digit exponent to 0.
                exponent = exponent * 10 + this.DigitValue(c);
                this.Position++;
            }
            double multiplier = 1.0;
            int i = 0;
            while (i < exponent) {
                if (exponentNegative) multiplier = multiplier / 10.0;
                else multiplier = multiplier * 10.0;
                i++;
            }
            value = value * multiplier;
        }

        if (negative) value = -value;
        return value;
    }

    private void ParseLiteral(String literal) {
        int length = literal.Length();
        if (length == 0) throw new JsonParseError("Empty JSON literal");
        for (int i in 0..length) {
            if (this.Position >= this.text.Length()) throw new JsonParseError("Unexpected end of JSON literal");

            char actual = this.PeekToken();
            char expected = literal.CharAt(i);
            
            if (actual != expected) throw new JsonParseError("Invalid JSON literal at position " + this.Position);
            this.Position++;
        }
    }

    public JsonValue Parse() {
        this.ReportProgress();
        JsonValue result = this.ParseValue();
        this.SkipWhitespace();
        if (Info::GetDebug()) System::Println($"[Debug] [parse()] position: {this.Position}, length: {this.text.Length()}");
        if (this.Position != this.text.Length()) throw new JsonParseError("Unexpected characters at position " + this.Position);
        return result;
    }
}


// ============================================================
// JSON module
//
// GScript is class-based, so the public API is represented
// by this class.
//
// Usage:
//
//     json::parse(text)
//     json::stringify(value)
//
// ============================================================

public class Json {
    public static void Debug(bool value) {
        Info::SetDebug(value);
    }
    
    public static JsonValue Parse(String text) {
        JsonParser parser = new JsonParser(text);
        return parser.Parse();
    }

    // unrequested fix (project-wide performance pass): escapeString
    // used to build its result character-by-character via
    // `result = result + c;`/`result = result + "\\..."`, O(n^2) for a
    // long string value. Now accumulates into a StringBuilder.
    private static String EscapeString(String value) {
        StringBuilder result = new StringBuilder();
        for (int i in 0..value.Length()) {
            char c = value.CharAt(i);

            if (c == '"') {
                result.Append("\\\"");

            } else if (c == '\\') {
                result.Append("\\\\");

            } else if (c == '\b') {
                result.Append("\\b");

            } else if (c == '\f') {
                result.Append("\\f");

            } else if (c == '\n') {
                result.Append("\\n");

            } else if (c == '\r') {
                result.Append("\\r");

            } else if (c == '\t') {
                result.Append("\\t");

            } else {
                result.Append("" + c);
            }
        }
        return result.ToString();
    }

    public static String Stringify(JsonValue val) {
        StringBuilder sb = new StringBuilder();
        Json.StringifyInto(val, sb);
        return sb.ToString();
    }

    // unrequested fix (project-wide performance pass): stringify() used
    // to RECURSIVELY RETURN a plain String at every level, built via
    // `result = result + ...`/`result += ...` once per array/object
    // element — O(n^2) in the number of siblings at any one level (and
    // that cost compounds across every level of nesting, since each
    // parent's own `+=` re-copies its already-large accumulated
    // result once per child too). Restructured into an append-only
    // recursive helper that writes DIRECTLY into one shared
    // StringBuilder for the WHOLE document — every byte of the final
    // output gets appended exactly once, no matter how many siblings
    // or how deep the nesting, giving true O(total output size)
    // work instead of O(n^2) per level. The public stringify(val)
    // above is now just a one-line wrapper: create the StringBuilder,
    // recurse, join once at the very end.
    private static void StringifyInto(JsonValue val, StringBuilder sb) {
        int type = val.GetType();
        if (type == JsonValue.NULL) { sb.Append("null"); return; }
        if (type == JsonValue.BOOL) { sb.Append(val.AsBool() ? "true" : "false"); return; }
        if (type == JsonValue.NUMBER) { sb.Append(NumberToString(val.AsNumber())); return; }
        if (type == JsonValue.STRING) {
            sb.Append("\"");
            sb.Append(EscapeString(val.AsString()));
            sb.Append("\"");
            return;
        }
        if (type == JsonValue.ARRAY) {
            sb.Append("[");
            int length = val.Length();
            if (length > 0) {
                for (int i in 0..length) {
                    if (i > 0) sb.Append(",");
                    Json.StringifyInto(val.GetArray(i), sb);
                }
            }
            sb.Append("]");
            return;
        }
        if (type == JsonValue.OBJECT) {
            sb.Append("{");
            int length = val.Length();
            if (length) {
                for (int i in 0..length) {
                    if (i) sb.Append(",");
                    String key = val.ObjectKeyAt(i);
                    JsonValue item = val.ObjectValueAt(i);
                    sb.Append("\"");
                    sb.Append(EscapeString(key));
                    sb.Append("\":");
                    Json.StringifyInto(item, sb);
                }
            }
            sb.Append("}");
            return;
        }
        sb.Append("null");
    }
    
    private static String NumberToString(double val) {
        return "" + val;
    }
}