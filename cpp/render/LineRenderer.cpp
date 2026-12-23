// render/LineRenderer.cpp - the Line3D draw: one small unlit program, one dynamic buffer. See LineRenderer.h.
#include "render/RenderInternal.h"
#include "render/LineRenderer.h"

namespace {
GLuint gLineProg = 0;
GLint  gLocVP = -1, gLocTex = -1, gLocUseTex = -1;
GLuint gLineVBO = 0;
bool   gLineFailed = false;

void ensureLineProgram() {
    if (gLineProg || gLineFailed) return;
    char* vsBuf = nullptr; int vsSz = 0; char* fsBuf = nullptr; int fsSz = 0;
    FileSystem::readFile("res://shaders/line.vert", &vsBuf, &vsSz);
    FileSystem::readFile("res://shaders/line.frag", &fsBuf, &fsSz);
    if (!vsBuf || !fsBuf) { gLineFailed = true; if (vsBuf) FileSystem::freeBuffer(vsBuf); if (fsBuf) FileSystem::freeBuffer(fsBuf); return; }
    GLuint v = compileShader(GL_VERTEX_SHADER, vsBuf);
    GLuint f = compileShader(GL_FRAGMENT_SHADER, fsBuf);
    FileSystem::freeBuffer(vsBuf);
    FileSystem::freeBuffer(fsBuf);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, v);
    glAttachShader(prog, f);
    glBindAttribLocation(prog, 0, "aPos");
    glBindAttribLocation(prog, 1, "aUV");
    glBindAttribLocation(prog, 2, "aColor");
    glLinkProgram(prog);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) { glDeleteProgram(prog); gLineFailed = true; return; }
    gLineProg = prog;
    gLocVP = glGetUniformLocation(prog, "uVP");
    gLocTex = glGetUniformLocation(prog, "uTex");
    gLocUseTex = glGetUniformLocation(prog, "uUseTex");
    glGenBuffers(1, &gLineVBO);
}
}  // namespace

void API_drawLineTriangles(const float* verts, int vertCount, const LineDrawParams& p, const float* VP) {
    if (!verts || vertCount < 3) return;
    ensureLineProgram();
    if (!gLineProg) return;
    if (!glIsProgram(gLineProg) || !glIsBuffer(gLineVBO)) {        // the GL context was lost and re-created: build again
        gLineProg = 0; gLineVBO = 0; gLineFailed = false;
        ensureLineProgram();
        if (!gLineProg) return;
    }
    const GLsizei stride = 9 * sizeof(float);

    glUseProgram(gLineProg);
    glUniformMatrix4fv(gLocVP, 1, GL_FALSE, VP);
    glUniform1f(gLocUseTex, p.texture ? 1.f : 0.f);
    if (p.texture) {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, p.texture);
        glUniform1i(gLocTex, 0);
    }
    glBindBuffer(GL_ARRAY_BUFFER, gLineVBO);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)vertCount * stride, verts, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, (void*)(3 * sizeof(float)));
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, (void*)(5 * sizeof(float)));

    const bool cullWasOn = glIsEnabled(GL_CULL_FACE) == GL_TRUE;
    glDisable(GL_CULL_FACE);                                       // a ribbon is seen from both sides
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, p.additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
    if (p.depthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    glDepthMask(p.depthWrite ? GL_TRUE : GL_FALSE);

    glDrawArrays(GL_TRIANGLES, 0, vertCount);

    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    if (cullWasOn) glEnable(GL_CULL_FACE);
    if (p.texture) glBindTexture(GL_TEXTURE_2D, 0);
    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glUseProgram(API_gProg);                                       // restore the scene shader's state (as API_drawDebugWireSphere does)
    if (API_loc_aPos  >= 0) glEnableVertexAttribArray(API_loc_aPos);
    if (API_loc_aNorm >= 0) glEnableVertexAttribArray(API_loc_aNorm);
    if (API_loc_aUV   >= 0) glEnableVertexAttribArray(API_loc_aUV);
}
