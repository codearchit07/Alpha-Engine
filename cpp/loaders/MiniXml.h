#pragma once
// =============================================================================
// loaders/MiniXml.h  -  a small XML reader (elements, attributes, nesting, comments, entities)
// =============================================================================
// Enough for scene files: <?xml?> prolog, <!-- comments -->, <!DOCTYPE>, <tag a="1" b='2'>, <tag/>, text, and the
// five predefined entities. No namespaces, CDATA or DTD processing. Errors carry a line number.
//
//   MiniXml::Document doc; std::string err;
//   if (!doc.parse(text, len, err)) LOGE("%s", err.c_str());
//   const MiniXml::Element& root = doc.root;           // the single top-level element
//   for (const auto& c : root.children) c.str("name", "");
// =============================================================================
#include <string>
#include <vector>
#include <cstring>
#include <cstdlib>

namespace MiniXml {

struct Element {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attrs;
    std::vector<Element> children;
    std::string text;          // concatenated, trimmed character data directly inside this element
    int line = 0;

    const std::string* find(const char* key) const {
        for (const auto& a : attrs) if (a.first == key) return &a.second;
        return nullptr;
    }
    bool        has(const char* key) const { return find(key) != nullptr; }
    std::string str(const char* key, const char* def = "") const { const std::string* v = find(key); return v ? *v : std::string(def); }
    float       num(const char* key, float def = 0.f) const { const std::string* v = find(key); return v ? (float)atof(v->c_str()) : def; }
    int         integer(const char* key, int def = 0) const { const std::string* v = find(key); return v ? atoi(v->c_str()) : def; }
    bool        boolean(const char* key, bool def) const {
        const std::string* v = find(key); if (!v) return def;
        return *v == "true" || *v == "1" || *v == "yes" || *v == "True";
    }
    const Element* child(const char* childName) const {
        for (const auto& c : children) if (c.name == childName) return &c;
        return nullptr;
    }
};

struct Document {
    Element root;

    bool parse(const char* s, size_t n, std::string& err) {
        P p{s, s + n, 1, ""};
        p.skipMisc();
        if (p.err.empty() && (p.cur >= p.end || *p.cur != '<')) p.fail("no root element");
        if (p.err.empty()) { root = Element(); p.element(root, 0); }
        if (p.err.empty()) { p.skipMisc(); if (p.err.empty() && p.cur < p.end) p.fail("content after the root element"); }
        err = p.err;
        return p.err.empty();
    }

private:
    struct P {
        const char* cur; const char* end; int line; std::string err;

        void fail(const char* msg) { if (err.empty()) { err = "line " + std::to_string(line) + ": " + msg; } }
        bool eof() const { return cur >= end; }
        void adv() { if (*cur == '\n') line++; cur++; }
        bool starts(const char* lit) const { size_t n = strlen(lit); return (size_t)(end - cur) >= n && !strncmp(cur, lit, n); }
        void skipWs() { while (!eof() && (*cur == ' ' || *cur == '\t' || *cur == '\r' || *cur == '\n')) adv(); }
        void skipPast(const char* lit, const char* what) {
            while (!eof() && !starts(lit)) adv();
            if (eof()) { fail(what); return; }
            for (size_t i = 0; i < strlen(lit); i++) adv();
        }
        // prolog / comments / doctype between and around elements
        void skipMisc() {
            for (;;) {
                skipWs();
                if (!err.empty() || eof()) return;
                if (starts("<?"))        skipPast("?>", "unterminated <? ?>");
                else if (starts("<!--")) skipPast("-->", "unterminated comment");
                else if (starts("<!"))   skipPast(">", "unterminated <! >");
                else return;
            }
        }
        static bool nameCh(char c) { return isalnum((unsigned char)c) || c == '_' || c == '-' || c == ':' || c == '.'; }
        std::string readName() {
            std::string r; while (!eof() && nameCh(*cur)) { r += *cur; adv(); }
            if (r.empty()) fail("expected a name");
            return r;
        }
        static void decode(std::string& s) {
            if (s.find('&') == std::string::npos) return;
            static const struct { const char* e; char c; } T[] = {{"&lt;",'<'},{"&gt;",'>'},{"&amp;",'&'},{"&quot;",'"'},{"&apos;",'\''}};
            std::string o; o.reserve(s.size());
            for (size_t i = 0; i < s.size();) {
                bool done = false;
                if (s[i] == '&') for (const auto& t : T) { size_t l = strlen(t.e); if (!s.compare(i, l, t.e)) { o += t.c; i += l; done = true; break; } }
                if (!done) o += s[i++];
            }
            s = o;
        }
        void element(Element& el, int depth) {
            if (depth > 64) { fail("elements nested too deeply"); return; }
            el.line = line;
            adv();                                   // '<'
            el.name = readName(); if (!err.empty()) return;
            for (;;) {                               // attributes
                skipWs();
                if (eof()) { fail("unterminated tag"); return; }
                if (*cur == '/' || *cur == '>') break;
                std::string k = readName(); if (!err.empty()) return;
                skipWs();
                if (eof() || *cur != '=') { fail("expected '=' after attribute name"); return; }
                adv(); skipWs();
                if (eof() || (*cur != '"' && *cur != '\'')) { fail("attribute value must be quoted"); return; }
                char q = *cur; adv();
                std::string v;
                while (!eof() && *cur != q) { v += *cur; adv(); }
                if (eof()) { fail("unterminated attribute value"); return; }
                adv();
                decode(v);
                el.attrs.emplace_back(k, v);
            }
            if (*cur == '/') {                       // <tag ... />
                adv();
                if (eof() || *cur != '>') { fail("expected '>' after '/'"); return; }
                adv(); return;
            }
            adv();                                   // '>'
            for (;;) {                               // content
                if (eof()) { fail(("missing </" + el.name + ">").c_str()); return; }
                if (starts("<!--")) { skipPast("-->", "unterminated comment"); if (!err.empty()) return; continue; }
                if (starts("<![CDATA[")) {
                    for (int i = 0; i < 9; i++) adv();
                    while (!eof() && !starts("]]>")) { el.text += *cur; adv(); }
                    if (eof()) { fail("unterminated CDATA"); return; }
                    for (int i = 0; i < 3; i++) adv();
                    continue;
                }
                if (starts("</")) {
                    adv(); adv();
                    std::string close = readName(); if (!err.empty()) return;
                    skipWs();
                    if (eof() || *cur != '>') { fail("expected '>' in closing tag"); return; }
                    adv();
                    if (close != el.name) { fail(("</" + close + "> closes <" + el.name + ">").c_str()); return; }
                    size_t a = el.text.find_first_not_of(" \t\r\n"), b = el.text.find_last_not_of(" \t\r\n");
                    el.text = (a == std::string::npos) ? std::string() : el.text.substr(a, b - a + 1);
                    decode(el.text);
                    return;
                }
                if (*cur == '<') {
                    if (cur + 1 < end && (cur[1] == '?' )) { skipPast("?>", "unterminated <? ?>"); if (!err.empty()) return; continue; }
                    el.children.emplace_back();
                    element(el.children.back(), depth + 1);
                    if (!err.empty()) return;
                    continue;
                }
                el.text += *cur; adv();
            }
        }
    };
};

}  // namespace MiniXml
