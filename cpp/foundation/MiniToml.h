#pragma once
// MiniToml.h — small TOML subset reader for DataObject assets (assets/Weapons/Rifle.toml).
//   [Label]              FIRST header, before any key: the asset's type label (returned in `section`, otherwise ignored)
//   [name]               later headers: a nested table  -> root.name = { ... }
//   [[name]]             an array of tables             -> root.name = [ {...}, {...} ]
//   key = "text" | 'text' | 12 | 1.5 | true | [1, 2, 3] | Resource("res://path")
//   # comment
// Result: an mj::Value object (same tree the [Export] provider already reads). Resource(...) values are stored as strings and
// also listed in `resources` (field -> path), so NodeObject/prefab fields can be resolved later.
#include "foundation/MiniJson.h"
#include <string>
#include <utility>
#include <vector>
#include <cstdlib>
#include <cctype>
namespace mtoml {
struct Result { mj::Value root; std::string section; std::vector<std::pair<std::string, std::string>> resources; std::string err; };

inline std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
inline bool value(const std::string& t, size_t& i, mj::Value& out, Result& r, const std::string& key);
inline bool quoted(const std::string& t, size_t& i, std::string& s) {
    char q = t[i++];
    for (; i < t.size() && t[i] != q; i++) {
        if (q == '"' && t[i] == '\\' && i + 1 < t.size()) {
            char c = t[++i]; s += c == 'n' ? '\n' : c == 't' ? '\t' : c;
        } else s += t[i];
    }
    if (i >= t.size()) return false;
    i++; return true;
}
inline bool value(const std::string& t, size_t& i, mj::Value& out, Result& r, const std::string& key) {
    while (i < t.size() && (t[i] == ' ' || t[i] == '\t')) i++;
    if (i >= t.size()) return false;
    if (t[i] == '"' || t[i] == '\'') { out.t = mj::Type::Str; return quoted(t, i, out.s); }
    if (t[i] == '[') {
        out.t = mj::Type::Arr; i++;
        for (;;) {
            while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == ',')) i++;
            if (i >= t.size()) return false;
            if (t[i] == ']') { i++; return true; }
            mj::Value e; if (!value(t, i, e, r, "")) return false; out.a.push_back(e);
        }
    }
    if (t.compare(i, 9, "Resource(") == 0) {
        i += 9; std::string p;
        while (i < t.size() && t[i] == ' ') i++;
        if (i >= t.size() || (t[i] != '"' && t[i] != '\'') || !quoted(t, i, p)) return false;
        while (i < t.size() && t[i] == ' ') i++;
        if (i >= t.size() || t[i] != ')') return false;
        i++; out.t = mj::Type::Str; out.s = p;
        if (!key.empty()) r.resources.push_back({key, p});
        return true;
    }
    size_t j = i; while (j < t.size() && t[j] != ',' && t[j] != ']' && t[j] != ' ' && t[j] != '\t') j++;
    std::string w = t.substr(i, j - i); i = j;
    if (w == "true" || w == "false") { out.t = mj::Type::Bool; out.b = (w == "true"); return true; }
    std::string n; for (char c : w) if (c != '_') n += c;
    char* end = nullptr; double d = strtod(n.c_str(), &end);
    if (!n.empty() && !*end) { out.t = mj::Type::Num; out.n = d; return true; }
    // a bare word (Scene = Lobby) is a string
    if (w.empty() || !(isalpha((unsigned char)w[0]) || w[0] == '_')) return false;
    for (char c : w) if (!(isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.' || c == '/')) return false;
    out.t = mj::Type::Str; out.s = w; return true;
}
// firstHeaderIsLabel: the first [Header] before any key is the asset's type label (DataObject files). engine_config.toml passes false.
inline bool parse(const std::string& text, Result& r, bool firstHeaderIsLabel = true) {
    r.root = mj::Value(); r.root.t = mj::Type::Obj;
    int curKey = -1, curItem = -1;                 // where `key = value` lines go: root, root.vals[curKey], or root.vals[curKey].a[curItem]
    bool anyKey = false;
    auto cur = [&]() -> mj::Value& {
        if (curKey < 0) return r.root;
        mj::Value& v = r.root.vals[curKey];
        return curItem < 0 ? v : v.a[curItem];
    };
    auto slot = [&](const std::string& name, mj::Type t) -> int {
        for (size_t k = 0; k < r.root.keys.size(); k++) if (r.root.keys[k] == name) return (int)k;
        mj::Value v; v.t = t; r.root.keys.push_back(name); r.root.vals.push_back(v);
        return (int)r.root.keys.size() - 1;
    };
    size_t pos = 0; int line = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos); if (nl == std::string::npos) nl = text.size();
        std::string ln = text.substr(pos, nl - pos); pos = nl + 1; line++;
        bool inQ = false; char q = 0;                                    // strip a trailing # comment (outside quotes)
        for (size_t k = 0; k < ln.size(); k++) {
            if (inQ) { if (ln[k] == q) inQ = false; }
            else if (ln[k] == '"' || ln[k] == '\'') { inQ = true; q = ln[k]; }
            else if (ln[k] == '#') { ln.resize(k); break; }
        }
        ln = trim(ln); if (ln.empty()) continue;
        if (ln[0] == '[') {
            const bool arr = ln.size() > 1 && ln[1] == '[';
            size_t close = ln.find(']');
            if (close == std::string::npos) { r.err = "line " + std::to_string(line) + ": unclosed ["; return false; }
            std::string name = trim(ln.substr(arr ? 2 : 1, close - (arr ? 2 : 1)));
            if (firstHeaderIsLabel && !arr && !anyKey && r.section.empty()) { r.section = name; continue; }     // the type label
            if (name.empty()) { r.err = "line " + std::to_string(line) + ": empty table name"; return false; }
            if (arr) {
                curKey = slot(name, mj::Type::Arr);
                if (r.root.vals[curKey].t != mj::Type::Arr) { r.err = "line " + std::to_string(line) + ": '" + name + "' is not an array"; return false; }
                mj::Value item; item.t = mj::Type::Obj; r.root.vals[curKey].a.push_back(item);
                curItem = (int)r.root.vals[curKey].a.size() - 1;
            } else { curKey = slot(name, mj::Type::Obj); curItem = -1; }
            continue;
        }
        size_t eq = ln.find('=');
        if (eq == std::string::npos) { r.err = "line " + std::to_string(line) + ": expected key = value"; return false; }
        std::string key = trim(ln.substr(0, eq)); size_t i = eq + 1; mj::Value v;
        if (key.empty() || !value(ln, i, v, r, curKey < 0 ? key : "")) { r.err = "line " + std::to_string(line) + ": bad value for '" + key + "'"; return false; }
        mj::Value& c = cur(); c.keys.push_back(key); c.vals.push_back(v);
        anyKey = true;
    }
    return true;
}
} // namespace mtoml
