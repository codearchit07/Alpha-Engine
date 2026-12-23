#pragma once
// loaders/XmlAttrs.h  --  attribute helpers shared by the scene loader (world/SceneParseV2) and the XML UI inflater (view/XmlInflater).
// The namespace prefix of an attribute is ignored: "alpha:name" == "name". Header-only, std only (host-testable).
#include "loaders/MiniXml.h"
#include <string>
#include <string.h>
#include <stdlib.h>
#include <strings.h>

namespace XmlAttrs {

inline const std::string* ptr(const MiniXml::Element& e, const char* key) {
    for (const auto& a : e.attrs) {
        const char* n = a.first.c_str();
        const char* c = strrchr(n, ':'); if (c) n = c + 1;
        if (!strcmp(n, key)) return &a.second;
    }
    return nullptr;
}
inline bool        has  (const MiniXml::Element& e, const char* k) { return ptr(e, k) != nullptr; }
inline std::string str  (const MiniXml::Element& e, const char* k, const char* d = "") { const std::string* v = ptr(e, k); return v ? *v : std::string(d); }
inline float       num  (const MiniXml::Element& e, const char* k, float d)           { const std::string* v = ptr(e, k); return v ? (float)atof(v->c_str()) : d; }
inline int         integer(const MiniXml::Element& e, const char* k, int d)           { const std::string* v = ptr(e, k); return v ? atoi(v->c_str()) : d; }
inline bool        boolean(const MiniXml::Element& e, const char* k, bool d) {
    const std::string* v = ptr(e, k); if (!v) return d;
    return !strcasecmp(v->c_str(), "true") || *v == "1" || !strcasecmp(v->c_str(), "yes");
}
inline bool ieq(const std::string& a, const char* b) { return !strcasecmp(a.c_str(), b); }

// "@+id/foo" / "@id/foo" -> "foo". Anything else is returned unchanged.
inline std::string idOf(const std::string& raw) {
    if (raw.size() > 1 && raw[0] == '@') { size_t s = raw.rfind('/'); if (s != std::string::npos) return raw.substr(s + 1); }
    return raw;
}
inline bool isRef(const std::string& raw) { return raw.compare(0, 4, "@id/") == 0 || raw.compare(0, 5, "@+id/") == 0; }

// "x,y,z" or "x y z"; a single number fills every slot. Returns how many numbers were read.
inline int floats(const std::string& v, float* out, int maxN) {
    char tmp[256]; strncpy(tmp, v.c_str(), 255); tmp[255] = 0;
    for (char* c = tmp; *c; c++) if (*c == ',') *c = ' ';
    int n = 0; char* save = nullptr;
    for (char* t = strtok_r(tmp, " \t", &save); t && n < maxN; t = strtok_r(nullptr, " \t", &save)) out[n++] = (float)atof(t);
    if (n == 1) for (int i = 1; i < maxN; i++) out[i] = out[0];
    return n;
}

// "Transform3D(px,py,pz, rx,ry,rz, sx,sy,sz)": position, rotation (degrees), scale. 3 values = position only, 6 = position + rotation.
// Slots that are not given keep what the caller passed in. Returns false if the text is not a Transform3D(...) of 3, 6 or 9 numbers.
inline bool transform3D(const std::string& v, float* pos, float* rot, float* scl) {
    size_t a = v.find('('), b = v.rfind(')');
    if (a == std::string::npos || b == std::string::npos || b < a) return false;
    std::string head = v.substr(0, a);
    while (!head.empty() && isspace((unsigned char)head.back())) head.pop_back();
    size_t s = 0; while (s < head.size() && isspace((unsigned char)head[s])) s++;
    if (strcasecmp(head.c_str() + s, "Transform3D") != 0) return false;
    float f[9]; std::string inner = v.substr(a + 1, b - a - 1);
    int n = 0; { char tmp[256]; strncpy(tmp, inner.c_str(), 255); tmp[255] = 0; for (char* c = tmp; *c; c++) if (*c == ',') *c = ' ';
                 char* save = nullptr; for (char* t = strtok_r(tmp, " \t", &save); t && n < 9; t = strtok_r(nullptr, " \t", &save)) f[n++] = (float)atof(t); }
    if (n != 3 && n != 6 && n != 9) return false;
    for (int i = 0; i < 3; i++) pos[i] = f[i];
    if (n >= 6) for (int i = 0; i < 3; i++) rot[i] = f[3 + i];
    if (n == 9) for (int i = 0; i < 3; i++) scl[i] = f[6 + i];
    return true;
}

// "res://Models/a.glb" / "assets://Models/a.glb" -> "Models/a.glb" (the loaders take paths relative to the assets root).
// A leading "Scripts/" directory is mapped to the real "scripts/" so a scene may write res://Scripts/X.gs (assets are case-sensitive).
inline std::string assetPath(const std::string& raw) {
    std::string s = raw;
    if (s.compare(0, 9, "assets://") == 0) s = s.substr(9); else if (s.compare(0, 6, "res://") == 0) s = s.substr(6);
    if (s.size() > 8 && !strncasecmp(s.c_str(), "scripts/", 8)) s = "scripts/" + s.substr(8);
    return s;
}
// the form AddScript() / scripts.json normalisation use
inline std::string scriptPath(const std::string& raw) { return "res://" + assetPath(raw); }

} // namespace XmlAttrs
