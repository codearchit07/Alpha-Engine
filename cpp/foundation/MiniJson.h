#pragma once
// =============================================================================
// engine/MiniJson.h — small, dependency-free JSON reader for data files
// (game.data ...).
//
//   mj::Value root; std::string err;
//   if (!mj::parse(text, len, root, &err)) ...
//   const mj::Value* teams = root.get("teams");
//   for (const mj::Value& t : teams->a) { int id = (int)t.get("id")->num(); }
//
// Lenient on purpose so hand-edited game data is forgiving:
//   * // line comments and /* block comments */
//   * trailing commas
//   * a MISSING comma between two array items / object members (accepted, and
//     reported through the optional `warn` string so it can be fixed)
// Errors carry the line and column, e.g. "expected ':' (line 12, column 5)".
// Values are copied into a tree; parse once at load time, not per frame.
// =============================================================================
#include <string>
#include <vector>
#include <cstdlib>
#include <cstring>

namespace mj {

enum class Type { Null, Bool, Num, Str, Arr, Obj };

struct Value {
    Type t = Type::Null;
    bool b = false;
    double n = 0.0;
    std::string s;
    std::vector<Value>       a;      // array items
    std::vector<std::string> keys;   // object keys   (parallel to vals)
    std::vector<Value>       vals;   // object values

    bool isObj() const { return t == Type::Obj; }
    bool isArr() const { return t == Type::Arr; }
    bool isStr() const { return t == Type::Str; }
    bool isNum() const { return t == Type::Num; }

    // Object member lookup (nullptr if this isn't an object or the key is absent).
    const Value* get(const char* key) const {
        if (t != Type::Obj) return nullptr;
        for (size_t i = 0; i < keys.size(); i++) if (keys[i] == key) return &vals[i];
        return nullptr;
    }
    // Typed reads with defaults (also work on a nullptr-derived chain via the static helpers below).
    double      num (double d = 0.0)      const { return t == Type::Num ? n : (t == Type::Bool ? (b ? 1.0 : 0.0) : d); }
    int         i32 (int d = 0)           const { return t == Type::Num ? (int)n : d; }
    bool        bln (bool d = false)      const { return t == Type::Bool ? b : (t == Type::Num ? n != 0.0 : d); }
    const char* str (const char* d = "")  const { return t == Type::Str ? s.c_str() : d; }
};

// Convenience: read member `key` of `v` with a default when v/key is missing.
inline double      getNum(const Value* v, const char* key, double d = 0.0)           { const Value* m = v ? v->get(key) : nullptr; return m ? m->num(d) : d; }
inline int         getInt(const Value* v, const char* key, int d = 0)                { const Value* m = v ? v->get(key) : nullptr; return m ? m->i32(d) : d; }
inline bool        getBool(const Value* v, const char* key, bool d = false)          { const Value* m = v ? v->get(key) : nullptr; return m ? m->bln(d) : d; }
inline const char* getStr(const Value* v, const char* key, const char* d = "")       { const Value* m = v ? v->get(key) : nullptr; return m ? m->str(d) : d; }
// Read a numeric array member into out[0..n-1]; returns how many were read.
inline int getNumArray(const Value* v, const char* key, float* out, int n) {
    const Value* m = v ? v->get(key) : nullptr;
    if (!m || m->t != Type::Arr) return 0;
    int c = 0; for (const Value& e : m->a) { if (c >= n) break; out[c++] = (float)e.num(); }
    return c;
}

namespace detail {
struct Parser {
    const char* base = nullptr; const char* p; const char* end; std::string err; int depth = 0;
    const char* errPtr = nullptr; const char* warnPtr = nullptr;
    void ws() {
        for (;;) {
            while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
            if (p + 1 < end && p[0] == '/' && p[1] == '/') { while (p < end && *p != '\n') p++; continue; }
            if (p + 1 < end && p[0] == '/' && p[1] == '*') { p += 2; while (p + 1 < end && !(p[0] == '*' && p[1] == '/')) p++; p += (p + 1 < end) ? 2 : 0; continue; }
            break;
        }
    }
    bool fail(const char* m) { if (err.empty()) { err = m; errPtr = p; } return false; }
    static bool startsValue(char c) { return c == '{' || c == '[' || c == '"' || c == '-' || (c >= '0' && c <= '9') || c == 't' || c == 'f' || c == 'n'; }
    bool str(std::string& out) {
        if (p >= end || *p != '"') return fail("expected string");
        p++;
        while (p < end && *p != '"') {
            if (*p == '\\' && p + 1 < end) {
                p++;
                switch (*p) { case 'n': out += '\n'; break; case 't': out += '\t'; break; case 'r': out += '\r'; break;
                              case 'b': out += '\b'; break; case 'f': out += '\f'; break;
                              case 'u': { if (p + 4 < end) { unsigned cp = (unsigned)strtoul(std::string(p + 1, 4).c_str(), nullptr, 16); if (cp < 0x80) out += (char)cp; else out += '?'; p += 4; } break; }
                              default: out += *p; }
                p++;
            } else out += *p++;
        }
        if (p >= end) return fail("unterminated string");
        p++; return true;
    }
    bool value(Value& v) {
        if (++depth > 64) return fail("nesting too deep");
        ws();
        if (p >= end) { depth--; return fail("unexpected end"); }
        bool ok = true;
        char c = *p;
        if (c == '{') {
            v.t = Type::Obj; p++;
            for (;;) {
                ws();
                if (p < end && *p == '}') { p++; break; }
                std::string k; if (!str(k)) { ok = false; break; }
                ws(); if (p >= end || *p != ':') { ok = fail("expected ':'"); break; } p++;
                Value child; if (!value(child)) { ok = false; break; }
                v.keys.push_back(k); v.vals.push_back(std::move(child));
                ws();
                if (p < end && *p == ',') { p++; continue; }
                if (p < end && *p == '}') { p++; break; }
                if (p < end && *p == '"') { if (!warnPtr) warnPtr = p; continue; }   // missing comma: accept
                ok = fail("expected ',' or '}'"); break;
            }
        } else if (c == '[') {
            v.t = Type::Arr; p++;
            for (;;) {
                ws();
                if (p < end && *p == ']') { p++; break; }
                Value child; if (!value(child)) { ok = false; break; }
                v.a.push_back(std::move(child));
                ws();
                if (p < end && *p == ',') { p++; continue; }
                if (p < end && *p == ']') { p++; break; }
                if (p < end && startsValue(*p)) { if (!warnPtr) warnPtr = p; continue; }   // missing comma: accept
                ok = fail("expected ',' or ']'"); break;
            }
        } else if (c == '"') { v.t = Type::Str; ok = str(v.s); }
        else if (end - p >= 4 && !strncmp(p, "true", 4))  { v.t = Type::Bool; v.b = true;  p += 4; }
        else if (end - p >= 5 && !strncmp(p, "false", 5)) { v.t = Type::Bool; v.b = false; p += 5; }
        else if (end - p >= 4 && !strncmp(p, "null", 4))  { v.t = Type::Null; p += 4; }
        else {
            char* q = nullptr; double d = strtod(p, &q);
            if (q == p) ok = fail("unexpected character");
            else { v.t = Type::Num; v.n = d; p = q; }
        }
        depth--; return ok;
    }
};
} // namespace detail

inline std::string where(const char* base, const char* at) {
    int line = 1, col = 1;
    for (const char* q = base; q < at; q++) { if (*q == '\n') { line++; col = 1; } else col++; }
    return "line " + std::to_string(line) + ", column " + std::to_string(col);
}

// Parse `len` bytes of JSON text into `out`. Returns false (and fills *err,
// with line/column) on error. *warn (optional) is set when something was
// accepted but should be fixed (a missing comma).
inline bool parse(const char* text, size_t len, Value& out, std::string* err = nullptr, std::string* warn = nullptr) {
    detail::Parser ps; ps.base = text; ps.p = text; ps.end = text + len;
    // tolerate a UTF-8 BOM
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) ps.p += 3;
    bool ok = ps.value(out);
    if (!ok && err) *err = ps.err + " (" + where(text, ps.errPtr ? ps.errPtr : ps.p) + ")";
    if (ok && warn && ps.warnPtr) *warn = "missing comma before " + where(text, ps.warnPtr);
    return ok;
}

} // namespace mj
