#pragma once
// G# preprocessor: a deliberately small subset of C's, run on the raw source before lexing.
//
//   #define NAME            // defined, empty value (true in #if)
//   #define NAME tokens     // object-like macro: NAME is replaced by tokens (no parameters, no ## or #)
//   #undef NAME
//   #if expr / #ifdef NAME / #ifndef NAME / #elif expr / #else / #endif
//
// expr: integers, true/false, NAME (its value, 0 when undefined), defined(NAME) / defined NAME, ! && || == != < <= > >= ( ).
// Directive lines and skipped lines become empty lines, so every line number reported later still matches the file.
// Macros are never expanded inside string/char literals or comments. The compiler predefines GS_VM or GS_AOT, and `-DNAME[=v]`.
#include "gs_types.h"
#include <map>
#include <set>

namespace gspp {

inline map<string, string>& predefined() { static map<string, string> m; return m; }
inline void define(const string& name, const string& value = "1") { predefined()[name] = value; }

class Preprocessor {
    map<string, string> macros_;
    struct Cond { bool parentActive; bool taken; bool active; bool sawElse; int line; };
    vector<Cond> conds_;

    [[noreturn]] static void fail(int line, int span, const string& msg, const string& hint = "") {
        throw SyntaxError("GS0020", msg, line, 1, span > 0 ? span : 1, hint);
    }
    static bool isIdStart(char c) { return isalpha((unsigned char)c) || c == '_'; }
    static bool isIdChar(char c)  { return isalnum((unsigned char)c) || c == '_'; }
    bool active() const { return conds_.empty() || conds_.back().active; }

    // ---- #if expression ----
    struct ExprParser {
        Preprocessor& pp; const string& s; size_t i{0}; int line; int depth{0};
        ExprParser(Preprocessor& p, const string& str, int ln) : pp(p), s(str), line(ln) {}
        void ws() { while (i < s.size() && isspace((unsigned char)s[i])) ++i; }
        bool eat(const char* t) { ws(); size_t n = strlen(t); if (s.compare(i, n, t) == 0) { i += n; return true; } return false; }
        long long orExpr() { long long v = andExpr(); while (eat("||")) { long long r = andExpr(); v = (v || r); } return v; }
        long long andExpr() { long long v = cmpExpr(); while (eat("&&")) { long long r = cmpExpr(); v = (v && r); } return v; }
        long long cmpExpr() {
            long long v = unary();
            for (;;) {
                if (eat("==")) v = (v == unary());
                else if (eat("!=")) v = (v != unary());
                else if (eat("<=")) v = (v <= unary());
                else if (eat(">=")) v = (v >= unary());
                else if (eat("<"))  v = (v <  unary());
                else if (eat(">"))  v = (v >  unary());
                else return v;
            }
        }
        long long unary() {
            ws();
            if (i < s.size() && s[i] == '!' && !(i + 1 < s.size() && s[i + 1] == '=')) { ++i; return !unary(); }
            if (eat("(")) { long long v = orExpr(); if (!eat(")")) fail(line, (int)s.size(), "Missing ')' in #if expression"); return v; }
            return primary();
        }
        long long primary() {
            ws();
            if (i >= s.size()) fail(line, (int)s.size(), "Incomplete #if expression", "Write a condition such as: #if defined(DEBUG) || LEVEL > 2");
            if (isdigit((unsigned char)s[i])) {
                size_t j = i; while (j < s.size() && isalnum((unsigned char)s[j])) ++j;
                long long v = strtoll(s.substr(i, j - i).c_str(), nullptr, 0); i = j; return v;
            }
            if (isIdStart(s[i])) {
                size_t j = i; while (j < s.size() && isIdChar(s[j])) ++j;
                string id = s.substr(i, j - i); i = j;
                if (id == "true") return 1;
                if (id == "false") return 0;
                if (id == "defined") {
                    bool paren = eat("(");
                    ws(); size_t k = i; while (k < s.size() && isIdChar(s[k])) ++k;
                    string name = s.substr(i, k - i); i = k;
                    if (name.empty()) fail(line, (int)s.size(), "defined needs a macro name", "Write defined(NAME).");
                    if (paren && !eat(")")) fail(line, (int)s.size(), "Missing ')' after defined(NAME");
                    return pp.macros_.count(name) ? 1 : 0;
                }
                return pp.valueOf(id, line, 0);
            }
            fail(line, (int)s.size(), string("Unexpected '") + s[i] + "' in #if expression");
        }
    };
    long long valueOf(const string& id, int line, int depth) {
        auto it = macros_.find(id);
        if (it == macros_.end()) return 0;                       // undefined names are 0, like C
        if (depth > 16) fail(line, 0, "Macro '" + id + "' expands to itself");
        string v = it->second;
        size_t a = v.find_first_not_of(" \t"); if (a == string::npos) return 1;   // `#define NAME` is "true"
        v = v.substr(a);
        ExprParser ep(*this, v, line); ep.depth = depth + 1;
        long long r = ep.orExpr();
        return r;
    }
    bool evalCond(const string& text, int line) {
        string t = text;
        ExprParser ep(*this, t, line);
        long long v = ep.orExpr();
        ep.ws();
        if (ep.i < t.size()) fail(line, (int)t.size(), "Unexpected text in #if expression: '" + t.substr(ep.i) + "'");
        return v != 0;
    }

    // ---- macro expansion in ordinary code lines ----
    string expandLine(const string& line, bool& inBlock, int lineNo) {
        string out;
        size_t n = line.size();
        for (size_t i = 0; i < n; ) {
            char c = line[i];
            if (inBlock) {
                if (c == '*' && i + 1 < n && line[i + 1] == '/') { out += "*/"; i += 2; inBlock = false; }
                else out += line[i++];
                continue;
            }
            if (c == '/' && i + 1 < n && line[i + 1] == '/') { out += line.substr(i); break; }
            if (c == '/' && i + 1 < n && line[i + 1] == '*') { out += "/*"; i += 2; inBlock = true; continue; }
            if (c == '"' || c == '\'' || (c == 'r' && i + 1 < n && line[i + 1] == '"' && (i == 0 || !isIdChar(line[i - 1])))) {
                bool raw = (c == 'r'); char q = raw ? '"' : c;
                size_t j = i + (raw ? 2 : 1); out += line.substr(i, j - i);
                while (j < n && line[j] != q) { if (!raw && line[j] == '\\' && j + 1 < n) { out += line[j++]; } out += line[j++]; }
                if (j < n) out += line[j++];
                i = j; continue;
            }
            if (isIdStart(c) && (i == 0 || !isIdChar(line[i - 1]))) {
                size_t j = i; while (j < n && isIdChar(line[j])) ++j;
                string id = line.substr(i, j - i);
                auto it = macros_.find(id);
                if (it != macros_.end()) out += expandName(id, lineNo, 0);
                else out += id;
                i = j; continue;
            }
            out += line[i++];
        }
        return out;
    }
    string expandName(const string& id, int lineNo, int depth) {
        auto it = macros_.find(id);
        if (it == macros_.end()) return id;
        if (depth > 16) fail(lineNo, 0, "Macro '" + id + "' expands to itself");
        const string& v = it->second;
        string out;
        for (size_t i = 0; i < v.size(); ) {
            if (v[i] == '"' || v[i] == '\'') {                          // literals inside a macro value are copied untouched
                char q = v[i]; out += v[i++];
                while (i < v.size() && v[i] != q) { if (v[i] == '\\' && i + 1 < v.size()) out += v[i++]; out += v[i++]; }
                if (i < v.size()) out += v[i++];
                continue;
            }
            if (isIdStart(v[i]) && (i == 0 || !isIdChar(v[i - 1]))) {
                size_t j = i; while (j < v.size() && isIdChar(v[j])) ++j;
                string w = v.substr(i, j - i);
                out += (w == id) ? w : expandName(w, lineNo, depth + 1);
                i = j;
            } else out += v[i++];
        }
        return out;
    }

public:
    string run(const string& src) {
        macros_ = predefined();
        string out;
        out.reserve(src.size());
        bool inBlock = false;
        size_t pos = 0; int lineNo = 0;
        bool anyDirective = false;
        for (char ch : src) if (ch == '#') { anyDirective = true; break; }
        bool anyMacro = anyDirective || !macros_.empty();
        if (!anyMacro) return src;
        while (pos <= src.size()) {
            size_t nl = src.find('\n', pos);
            string ln = src.substr(pos, nl == string::npos ? string::npos : nl - pos);
            ++lineNo;
            size_t f = ln.find_first_not_of(" \t\r");
            bool directive = !inBlock && f != string::npos && ln[f] == '#';
            if (directive) {
                string body = ln.substr(f + 1);
                size_t cm = body.find("//"); if (cm != string::npos) body = body.substr(0, cm);   // trailing line comment
                while (!body.empty() && isspace((unsigned char)body.back())) body.pop_back();
                size_t a = body.find_first_not_of(" \t");
                string rest = a == string::npos ? "" : body.substr(a);
                size_t e = 0; while (e < rest.size() && isIdChar(rest[e])) ++e;
                string dir = rest.substr(0, e);
                string arg = rest.substr(e);
                size_t aa = arg.find_first_not_of(" \t"); arg = aa == string::npos ? "" : arg.substr(aa);
                int span = (int)ln.size();
                if (dir == "if" || dir == "ifdef" || dir == "ifndef") {
                    bool parent = active(), v = false;
                    if (parent) {
                        if (dir == "if") v = evalCond(arg, lineNo);
                        else {
                            if (arg.empty()) fail(lineNo, span, "#" + dir + " needs a macro name");
                            bool d = macros_.count(arg) > 0; v = (dir == "ifdef") ? d : !d;
                        }
                    }
                    conds_.push_back({parent, v, parent && v, false, lineNo});
                } else if (dir == "elif") {
                    if (conds_.empty()) fail(lineNo, span, "#elif without #if");
                    Cond& c = conds_.back();
                    if (c.sawElse) fail(lineNo, span, "#elif after #else");
                    if (c.parentActive && !c.taken) { bool v = evalCond(arg, lineNo); c.taken = v; c.active = v; }
                    else c.active = false;
                } else if (dir == "else") {
                    if (conds_.empty()) fail(lineNo, span, "#else without #if");
                    Cond& c = conds_.back();
                    if (c.sawElse) fail(lineNo, span, "duplicate #else");
                    c.sawElse = true;
                    c.active = c.parentActive && !c.taken; c.taken = true;
                } else if (dir == "endif") {
                    if (conds_.empty()) fail(lineNo, span, "#endif without #if");
                    conds_.pop_back();
                } else if (dir == "define") {
                    if (active()) {
                        size_t k = 0; while (k < arg.size() && isIdChar(arg[k])) ++k;
                        string name = arg.substr(0, k);
                        if (name.empty() || !isIdStart(name[0])) fail(lineNo, span, "#define needs a macro name", "Write #define NAME value");
                        if (k < arg.size() && arg[k] == '(') fail(lineNo, span, "function-like macros are not supported", "G# macros are object-like: #define NAME value");
                        string val = arg.substr(k); size_t va = val.find_first_not_of(" \t"); val = va == string::npos ? "" : val.substr(va);
                        macros_[name] = val;
                    }
                } else if (dir == "undef") {
                    if (active()) macros_.erase(arg);
                } else {
                    if (active()) fail(lineNo, span, "Unknown preprocessor directive '#" + dir + "'", "Supported: #define #undef #if #ifdef #ifndef #elif #else #endif");
                }
                // directive line -> empty line
            } else if (active()) {
                out += macros_.empty() ? ln : expandLine(ln, inBlock, lineNo);
                if (macros_.empty()) {                                  // still track block comments so '#' inside one is not a directive
                    for (size_t i = 0; i + 1 < ln.size(); ++i) {
                        if (!inBlock && ln[i] == '/' && ln[i + 1] == '/') break;
                        if (!inBlock && ln[i] == '/' && ln[i + 1] == '*') { inBlock = true; ++i; }
                        else if (inBlock && ln[i] == '*' && ln[i + 1] == '/') { inBlock = false; ++i; }
                    }
                }
            }
            if (nl == string::npos) break;
            out += '\n';
            pos = nl + 1;
        }
        if (!conds_.empty()) fail(conds_.back().line, 0, "#if without matching #endif", "Close the conditional with #endif.");
        return out;
    }
};

inline string preprocess(const string& src) { return Preprocessor().run(src); }

} // namespace gspp
