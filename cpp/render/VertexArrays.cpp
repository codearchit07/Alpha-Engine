// =============================================================================
// render/VertexArrays.cpp  -  see VertexArrays.h
// =============================================================================
#include "render/VertexArrays.h"
#include "render/RenderInternal.h"
#include <EGL/egl.h>
#include <string.h>

namespace {
const int STRIDE = (int)sizeof(GPUVert);   // same value as the file-local STRIDE in DrawCalls.cpp (pos3 norm3 uv2)
typedef void (*PFN_GenVA)(GLsizei, GLuint*);
typedef void (*PFN_BindVA)(GLuint);
typedef void (*PFN_DelVA)(GLsizei, const GLuint*);
PFN_GenVA  fnGen  = nullptr;
PFN_BindVA fnBind = nullptr;
PFN_DelVA  fnDel  = nullptr;
int        sState = 0;                // 0 = not probed, 1 = usable, -1 = not usable
GLuint     sBound = 0;                // the VAO currently bound (0 = default)

void probe() {
    sState = -1;
    // The slots are pinned in ProgramCache (aPos 0, aNorm 1, aUV 2); if the scene program ended up elsewhere (fallback link), do not use VAOs.
    if (API_loc_aPos != 0 || API_loc_aNorm != 1 || API_loc_aUV != 2) { LOGW("[VAO] scene attribute slots are not 0/1/2: per-draw attribute setup kept"); return; }
    const char* ver = (const char*)glGetString(GL_VERSION);
    const bool es3  = ver && strstr(ver, "OpenGL ES 3");
    const char* gen[]  = { "glGenVertexArrays",    "glGenVertexArraysOES"    };
    const char* bind[] = { "glBindVertexArray",    "glBindVertexArrayOES"    };
    const char* del[]  = { "glDeleteVertexArrays", "glDeleteVertexArraysOES" };
    if (es3) {                       // core names are only valid in an ES 3 context
        fnGen = (PFN_GenVA)eglGetProcAddress(gen[0]); fnBind = (PFN_BindVA)eglGetProcAddress(bind[0]); fnDel = (PFN_DelVA)eglGetProcAddress(del[0]);
    }
    if (!fnGen || !fnBind || !fnDel) {   // OES extension on an ES 2 context
        const char* ext = (const char*)glGetString(GL_EXTENSIONS);
        if (ext && strstr(ext, "GL_OES_vertex_array_object")) {
            fnGen = (PFN_GenVA)eglGetProcAddress(gen[1]); fnBind = (PFN_BindVA)eglGetProcAddress(bind[1]); fnDel = (PFN_DelVA)eglGetProcAddress(del[1]);
        }
    }
    if (fnGen && fnBind && fnDel) { sState = 1; LOGW("[VAO] vertex array objects available"); }
    else { fnGen = nullptr; fnBind = nullptr; fnDel = nullptr; LOGW("[VAO] not available: per-draw attribute setup kept"); }
}

GLuint make(GLuint vbo) {
    GLuint vao = 0;
    fnGen(1, &vao);
    if (!vao) return 0;
    fnBind(vao);
    GL_BindBuffer(GL_ARRAY_BUFFER, vbo);                       // (the buffer binding at glVertexAttribPointer time is captured by the VAO)
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, STRIDE, (void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, STRIDE, (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(2); glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, STRIDE, (void*)(6 * sizeof(float)));
    fnBind(0);
    GL_BindBuffer(GL_ARRAY_BUFFER, 0);
    sBound = 0;
    return vao;
}
} // namespace

bool VAO::Available() { if (!sState) probe(); return sState > 0; }

void VAO::Bind(GLuint vao) {
    if (sBound == vao || !fnBind) return;                       // already bound: no driver call
    fnBind(vao); sBound = vao;
}

GLuint VAO::ForBatch(StaticBatch& b, bool lod) {
    if (!Available()) return 0;
    GLuint& slot = lod ? b.lodVao : b.vao;
    const GLuint vbo = lod ? b.lodVbo : b.vbo;
    if (!slot && vbo) slot = make(vbo);
    return slot;
}

void VAO::DestroyBatch(StaticBatch& b) {
    if (fnDel) {
        if (b.vao)    { fnBind(0); sBound = 0; fnDel(1, &b.vao); }
        if (b.lodVao) { fnBind(0); sBound = 0; fnDel(1, &b.lodVao); }
    }
    b.vao = b.lodVao = 0;
}
