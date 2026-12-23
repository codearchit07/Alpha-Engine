// =============================================================================
// render/ShaderSource.cpp  -  shader file loader with #include resolution (see ShaderSource.h)
// =============================================================================
#include "render/ShaderSource.h"
#include "render/RenderInternal.h"   // FileSystem + logging, as every render/*.cpp
#include <string.h>

namespace {

bool readText(const std::string& path, std::string& out) {
    char* buf = nullptr; int sz = 0;
    if (!FileSystem::readFile(path.c_str(), &buf, &sz) || !buf) return false;
    out.assign(buf, (size_t)sz);
    FileSystem::freeBuffer(buf);
    return true;
}

// The directory part of "res://shaders/x.frag", including the trailing '/'.
std::string dirOf(const std::string& path) {
    const size_t s = path.rfind('/');
    return s == std::string::npos ? std::string() : path.substr(0, s + 1);
}

bool resolve(const std::string& path, int depth, std::string& out) {
    if (depth > 4) { LOGE("[Shader] #include nesting too deep at %s", path.c_str()); return false; }
    std::string text;
    if (!readText(path, text)) { LOGE("[Shader] cannot read %s", path.c_str()); return false; }
    const std::string dir = dirOf(path);
    size_t pos = 0;
    while (pos < text.size()) {
        size_t eol = text.find('\n', pos);
        const size_t end = (eol == std::string::npos) ? text.size() : eol;
        const std::string line = text.substr(pos, end - pos);
        const char* p = line.c_str();
        while (*p == ' ' || *p == '\t') ++p;
        if (strncmp(p, "#include", 8) == 0) {
            const char* q1 = strchr(p, '"');
            const char* q2 = q1 ? strchr(q1 + 1, '"') : nullptr;
            if (!q2) { LOGE("[Shader] malformed #include in %s", path.c_str()); return false; }
            if (!resolve(dir + std::string(q1 + 1, (size_t)(q2 - q1 - 1)), depth + 1, out)) return false;
            out += '\n';
        } else {
            out += line;
            if (eol != std::string::npos) out += '\n';
        }
        pos = (eol == std::string::npos) ? text.size() : eol + 1;
    }
    return true;
}

} // namespace

std::string ShaderSource_load(const char* path) {
    std::string out;
    if (!path || !resolve(path, 0, out)) out.clear();
    return out;
}
