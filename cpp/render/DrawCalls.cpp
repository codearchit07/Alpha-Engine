// =============================================================================
// render/DrawCalls.cpp  -  Draw-call helpers: skybox, ground, static batches, nodes
// (split out of the old render/*.cpp; shared state: RenderInternal.h, public API: RenderAPI.h)
// =============================================================================
#include "render/RenderInternal.h"
#include "render/VertexArrays.h"
#include "render/SceneVariants.h"
#include <vector>
#include <algorithm>


// =============================================================================
// Render draw-call helpers
// =============================================================================
static const int STRIDE=(int)sizeof(GPUVert);

void API_beginDraw(const float* /*P*/, const float* V) {
    glEnable(GL_CULL_FACE); glCullFace(GL_BACK); glFrontFace(GL_CCW);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glUseProgram(API_gProg);
    // FIX: LightSystem_apply() is documented as "called every frame from
    // API_beginDraw()" but nothing ever called it, so world.lgt (sun colour,
    // ambient, point lights, exposure, gamma, fog) and engine_config.toml's graphics
    // block never reached the shader — it just kept the hard-coded values set
    // once in API_init. This is why fogDensity in engine_config.toml did nothing.
    LightSystem_apply();
    // Non-skinned by default; only skinned draws switch this on (and off again).
    if (gLocSkinned >= 0) glUniform1f(gLocSkinned, 0.f);
    if (gLocAlphaCut >= 0) glUniform1f(gLocAlphaCut, 0.01f);   // default alpha test
    if (gLocJoints  >= 0) glDisableVertexAttribArray(gLocJoints);
    if (gLocWeights >= 0) glDisableVertexAttribArray(gLocWeights);
    // Camera world position from the (column-major, rigid) view matrix:
    // eye = -R^T * t
    if (gLocCamPos >= 0 && V) {
        float cx = -(V[0]*V[12] + V[1]*V[13] + V[2]*V[14]);
        float cy = -(V[4]*V[12] + V[5]*V[13] + V[6]*V[14]);
        float cz = -(V[8]*V[12] + V[9]*V[13] + V[10]*V[14]);
        glUniform3f(gLocCamPos, cx, cy, cz);
    }
    glUniform1i(API_loc_uTex,0); glActiveTexture(GL_TEXTURE0);
    if(API_loc_uTint>=0) glUniform4f(API_loc_uTint,0,0,0,0);
    if(API_loc_aPos >=0) glEnableVertexAttribArray(API_loc_aPos);
    if(API_loc_aNorm>=0) glEnableVertexAttribArray(API_loc_aNorm);
    if(API_loc_aUV  >=0) glEnableVertexAttribArray(API_loc_aUV);
}

void API_endDraw() {
    if(API_loc_aPos >=0) glDisableVertexAttribArray(API_loc_aPos);
    if(API_loc_aNorm>=0) glDisableVertexAttribArray(API_loc_aNorm);
    if(API_loc_aUV  >=0) glDisableVertexAttribArray(API_loc_aUV);
    if(gLocJoints   >=0) glDisableVertexAttribArray(gLocJoints);
    if(gLocWeights  >=0) glDisableVertexAttribArray(gLocWeights);
    glBindBuffer(GL_ARRAY_BUFFER,0);
    glDisable(GL_CULL_FACE);
}

void RenderInternal::bindVBOAttribs(GLuint vbo) {
    GL_BindBuffer(GL_ARRAY_BUFFER, vbo);
    if(API_loc_aPos >=0) GL_VertexAttribPointer(API_loc_aPos, 3,GL_FLOAT,GL_FALSE,STRIDE,(void*)0);
    if(API_loc_aNorm>=0) GL_VertexAttribPointer(API_loc_aNorm,3,GL_FLOAT,GL_FALSE,STRIDE,(void*)(3*sizeof(float)));
    if(API_loc_aUV  >=0) GL_VertexAttribPointer(API_loc_aUV,  2,GL_FLOAT,GL_FALSE,STRIDE,(void*)(6*sizeof(float)));
}

static void bindSkinAttribs(GLuint vbo) {
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    if(API_loc_aPos >=0) glVertexAttribPointer(API_loc_aPos, 3,GL_FLOAT,GL_FALSE,SKIN_STRIDE_BYTES,(void*)0);
    if(API_loc_aNorm>=0) glVertexAttribPointer(API_loc_aNorm,3,GL_FLOAT,GL_FALSE,SKIN_STRIDE_BYTES,(void*)(3*sizeof(float)));
    if(API_loc_aUV  >=0) glVertexAttribPointer(API_loc_aUV,  2,GL_FLOAT,GL_FALSE,SKIN_STRIDE_BYTES,(void*)(6*sizeof(float)));
    glEnableVertexAttribArray(gLocJoints);
    glVertexAttribPointer(gLocJoints, 4,GL_FLOAT,GL_FALSE,SKIN_STRIDE_BYTES,(void*)(8*sizeof(float)));
    glEnableVertexAttribArray(gLocWeights);
    glVertexAttribPointer(gLocWeights,4,GL_FLOAT,GL_FALSE,SKIN_STRIDE_BYTES,(void*)(12*sizeof(float)));
}

// ── Skydome ───────────────────────────────────────────────────────────────────
void API_drawSkybox(const float* VP_noTrans) {
    if(!gSkyTex||!gSkyProg||!gSkyVBO) return;
    glDepthMask(GL_FALSE); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDisable(GL_CULL_FACE);   // drawn after the scene: only still-empty (depth 1.0) pixels pass
    glUseProgram(gSkyProg);
    if(gSkyLocVP>=0)  glUniformMatrix4fv(gSkyLocVP,1,GL_FALSE,VP_noTrans);
    if(gSkyLocTex>=0) glUniform1i(gSkyLocTex,0);
    // Sky look controls (engine_config.toml "graphics": skyHaze / skySunSize / skySunGlow)
    if(gSkyLocSunDir >=0) glUniform3fv(gSkyLocSunDir, 1, gLightData.dirDir);
    if(gSkyLocSunCol >=0) glUniform3fv(gSkyLocSunCol, 1, gLightData.dirColor);
    if(gSkyLocFog    >=0) glUniform3fv(gSkyLocFog,    1, gLightData.fogColor);
    if(gSkyLocHaze   >=0) glUniform1f (gSkyLocHaze,   gSettings.graphics.skyHaze);
    if(gSkyLocSunSize>=0) glUniform1f (gSkyLocSunSize,gSettings.graphics.skySunSize);
    if(gSkyLocSunGlow>=0) glUniform1f (gSkyLocSunGlow,gSettings.graphics.skySunGlow);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,gSkyTex);
    glBindBuffer(GL_ARRAY_BUFFER,gSkyVBO);
    if(gSkyLocPos>=0){
        glEnableVertexAttribArray(gSkyLocPos);
        glVertexAttribPointer(gSkyLocPos,3,GL_FLOAT,GL_FALSE,12,(void*)0);
    }
    (Prof::countDraw(GL_TRIANGLES,gSkyVertCount), glDrawArrays(GL_TRIANGLES,0,gSkyVertCount));
    if(gSkyLocPos>=0) glDisableVertexAttribArray(gSkyLocPos);
    glBindBuffer(GL_ARRAY_BUFFER,0);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE); glCullFace(GL_BACK); glFrontFace(GL_CCW);
    // restore scene shader
    glUseProgram(API_gProg);
    glUniform1i(API_loc_uTex,0); glActiveTexture(GL_TEXTURE0);
    if(API_loc_aPos >=0) glEnableVertexAttribArray(API_loc_aPos);
    if(API_loc_aNorm>=0) glEnableVertexAttribArray(API_loc_aNorm);
    if(API_loc_aUV  >=0) glEnableVertexAttribArray(API_loc_aUV);
}

// ── Static batches ────────────────────────────────────────────────────────────
// One draw per visible chunk. Per chunk: frustum test (bounding sphere vs the 6 planes), distance test (render.drawDistance), projected-size
// test (render.cullMinAngle: a sphere that subtends under ~2 px is dropped), then the chunk is drawn from its LOD copy beyond render.lodDistance.
// The survivors are drawn nearest-first (render.sortOpaque, in 2 m steps so the order is stable from frame to frame): on a tile GPU the early depth test
// then kills the fragments of everything behind a near wall before their (expensive) shader runs. Everything here is opaque, so the order is
// only a speed matter. The counts feed the profiler's "Cull" row.
void API_drawStaticBatches(const float* VP, const FrustumPlane* frustum, float camX, float camY, float camZ) {
    if(!gBatchCount) return;
    float M[16]; matIdentity(M);
    float MVP[16]; matMul(MVP,VP,M);
    GL_CALL(glUniformMatrix4fv(API_loc_uMVP,  1,GL_FALSE,MVP));
    GL_CALL(glUniformMatrix4fv(API_loc_uModel,1,GL_FALSE,M));
    if(API_loc_uTint>=0) GL_CALL(glUniform4f(API_loc_uTint,0,0,0,0));
    const float lodD   = gSettings.render.lodDistance;
    const float maxD   = gSettings.render.drawDistance;
    const float minAng = gSettings.render.cullMinAngle;

    struct Vis { float key; int bi; bool lod; };   // lod: chunk is beyond lodDistance
    static std::vector<Vis> sVis;                      // reused every frame: no allocation in the draw loop
    sVis.clear();
    int seen = 0, cFrustum = 0, cDist = 0, cSize = 0;
    for(int bi=0;bi<gBatchCount;bi++){
        StaticBatch& b=gBatches[bi]; if(!b.vbo||!b.vertCount||b.shadowOnly) continue;
        seen++;
        if(frustum && !API_sphereInFrustum(frustum,b.cx,b.cy,b.cz,b.radius)) { cFrustum++; continue; }
        const float dx=b.cx-camX, dy=b.cy-camY, dz=b.cz-camZ;
        // squared distances throughout: no sqrt per chunk per frame
        const float cd2=dx*dx+dy*dy+dz*dz;
        if(maxD>0.f) { const float lim=maxD+b.radius; if(cd2>lim*lim) { cDist++; continue; } }
        if(minAng>0.f && b.radius*b.radius < minAng*minAng*cd2) { cSize++; continue; }
        const float lodLim=lodD+b.radius;
        sVis.push_back({ floorf(cd2*0.0625f), bi, lodLim<=0.f || cd2>lodLim*lodLim });   // sort key: squared distance (near to far)
    }
    if(gSettings.render.sortOpaque && sVis.size() > 1)
        std::sort(sVis.begin(), sVis.end(), [](const Vis& x, const Vis& y){ return x.key != y.key ? x.key < y.key : x.bi < y.bi; });

    // DEPTH PRE-PASS. The chunks are opaque but their shader (scene.frag) can discard, so the GPU cannot update depth early for them: a wall drawn
    // first is still shaded in full even when a nearer wall is drawn over it later - in a house interior most pixels are covered 3-5 times.
    // So the visible chunks are first drawn depth-only (assets/shaders/prepass.*: position + UV, the same alpha test, no colour), pushed a hair
    // farther by a polygon offset; then the scene shader runs with depth writes off and LEQUAL: the early depth test rejects every hidden
    // fragment before its shader starts, and each pixel is shaded exactly once. The offset makes the nearest surface always pass LEQUAL (the two
    // programs need not produce bit-identical depth); a surface only that much behind another may still pass, below a depth-buffer step.
    const bool prepass = gSettings.render.depthPrepass && !sVis.empty() && gPrepassProg && gPreLocMVP >= 0;
    if(prepass){
        glUseProgram(gPrepassProg);
        glUniformMatrix4fv(gPreLocMVP, 1, GL_FALSE, MVP);
        // this program reads attributes 0 (position) and 2 (UV): switch the scene program's arrays off, these on (restored below)
        if(API_loc_aPos >=0) glDisableVertexAttribArray(API_loc_aPos);
        if(API_loc_aNorm>=0) glDisableVertexAttribArray(API_loc_aNorm);
        if(API_loc_aUV  >=0) glDisableVertexAttribArray(API_loc_aUV);
        glEnableVertexAttribArray(0);
        glEnableVertexAttribArray(2);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(1.0f, 1.0f);
        GLuint preTex = (GLuint)-1, preVbo = 0;
        for(const Vis& v : sVis){
            StaticBatch& b=gBatches[v.bi];
            const bool useLod = b.lodVbo && v.lod;
            const GLuint vbo = useLod ? b.lodVbo : b.vbo;
            const GLuint tex = b.tex?b.tex:API_gWhiteTex;
            if(tex!=preTex){ glBindTexture(GL_TEXTURE_2D,tex); preTex=tex; }
            if(vbo!=preVbo){
                const GLuint vao = VAO::ForBatch(b, useLod);          // one bind instead of a buffer bind + two attribute pointers
                if(vao) VAO::Bind(vao);
                else {
                    VAO::Unbind();
                    glBindBuffer(GL_ARRAY_BUFFER, vbo);
                    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, STRIDE, (void*)0);
                    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, STRIDE, (void*)(6*sizeof(float)));
                }
                preVbo = vbo;
            }
            glDrawArrays(GL_TRIANGLES, 0, useLod?b.lodVerts:b.vertCount);
        }
        VAO::Unbind();
        glDisable(GL_POLYGON_OFFSET_FILL);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDisableVertexAttribArray(0);
        glDisableVertexAttribArray(2);
        if(API_loc_aPos >=0) glEnableVertexAttribArray(API_loc_aPos);
        if(API_loc_aNorm>=0) glEnableVertexAttribArray(API_loc_aNorm);
        if(API_loc_aUV  >=0) glEnableVertexAttribArray(API_loc_aUV);
        glUseProgram(API_gProg);
        glDepthMask(GL_FALSE);                                 // the depth is complete: the scene pass only tests against it
    }

    GLuint curTex = (GLuint)-1, curVbo = 0;
    int lodDrawn = 0;
    // two passes over the (already front-to-back sorted) chunks: the OPAQUE ones with the lean static shader (no discard: early depth rejection /
    // hidden-surface removal stays on), then the alpha-tested ones with the foliage shader. A variant that is not built means the full shader.
    for(int pass=0; pass<2; pass++){
        const SceneVariant& sv = SceneVariants_use(pass==0 ? SV_STATIC : SV_FOLIAGE);
        // this program's per-draw inputs (the chunk vertices are already in world space: uModel is the identity, uMVP the view-projection)
        if(sv.locMVP>=0)   glUniformMatrix4fv(sv.locMVP,1,GL_FALSE,MVP);
        if(sv.locModel>=0) glUniformMatrix4fv(sv.locModel,1,GL_FALSE,M);
        if(sv.locTint>=0)  glUniform4f(sv.locTint,0,0,0,0);
        if(sv.locInstanced>=0) glUniform1f(sv.locInstanced,0.f);
        curTex=(GLuint)-1; curVbo=0;
        for(const Vis& v : sVis){
            StaticBatch& b=gBatches[v.bi];
            if(b.alpha != (pass==1)) continue;
            const bool useLod = b.lodVbo && v.lod;
            const GLuint vbo = useLod ? b.lodVbo : b.vbo;
            const GLuint tex = b.tex?b.tex:API_gWhiteTex;
            if(tex!=curTex){ GL_BindTexture(GL_TEXTURE_2D,tex); curTex=tex; }
            if(vbo!=curVbo){
                const GLuint vao = VAO::ForBatch(b, useLod);
                if(vao) VAO::Bind(vao);
                else { VAO::Unbind(); bindVBOAttribs(vbo); }
                curVbo=vbo;
            }
            GL_DrawArrays(GL_TRIANGLES,0,useLod?b.lodVerts:b.vertCount);
            if(useLod) lodDrawn++;
        }
    }
    VAO::Unbind();                     // back to the default VAO: the nodes, foliage and every other path set their attributes the old way
    SceneVariants_use(SV_FULL);        // everything after this (characters, weapons, the ground) uses the full program again
    if(prepass) glDepthMask(GL_TRUE);                          // the nodes drawn after the chunks write depth again
    Prof::countCull(Prof::CullChunks,  seen);
    Prof::countCull(Prof::CullFrustum, cFrustum);
    Prof::countCull(Prof::CullDistance,cDist);
    Prof::countCull(Prof::CullSize,    cSize);
    Prof::countCull(Prof::CullLod,     lodDrawn);
}

// Depth-only: the chunks that touch the shadow area. The caller has begun the shadow pass.
void API_drawStaticBatchesShadow(float cx, float cz, float radius) {
    if(!gBatchCount || !gShadowProg) return;
    float M[16]; matIdentity(M);
    float MVP[16]; matMul(MVP,gCurShadowVP,M);
    glUniformMatrix4fv(gShadowLocMVP,1,GL_FALSE,MVP);
    glEnableVertexAttribArray(0);
    for(int bi=0;bi<gBatchCount;bi++){
        StaticBatch& b=gBatches[bi]; if(!b.vbo||!b.vertCount) continue;
        // per-cascade caster culling: the (coarse) vegetation shadows are only drawn into cascades up to foliage.shadowMaxCascade wide:
        // in a wide, low-resolution map a tree's shadow is a few texels and not worth its triangles
        if(b.shadowOnly && radius > gSettings.foliage.shadowMaxCascade) continue;
        const float dx=b.cx-cx, dz=b.cz-cz, rr=radius+b.radius;
        const float d2=dx*dx+dz*dz;
        if(d2>rr*rr) continue;
        // A chunk well away from the shadow centre casts its shadow from the simplified LOD copy (built at bake time): fewer
        // triangles in the depth pass, and the difference is below one shadow texel there.
        const float lodLim = 0.35f*radius + b.radius;            // nearest-surface distance > 0.35 * radius, as a squared compare
        const bool useLod = b.lodVbo && b.lodVerts > 0 && d2 > lodLim*lodLim;
        const GLuint vbo = useLod ? b.lodVbo : b.vbo;
        const int    cnt = useLod ? b.lodVerts : b.vertCount;
        const GLuint vao = VAO::ForBatch(b, useLod);
        if(vao) VAO::Bind(vao);                                      // one bind instead of a buffer bind + an attribute pointer
        else { VAO::Unbind(); glBindBuffer(GL_ARRAY_BUFFER,vbo); glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,STRIDE,(void*)0); }
        (Prof::countDraw(GL_TRIANGLES,cnt), glDrawArrays(GL_TRIANGLES,0,cnt));
    }
    VAO::Unbind();
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER,0);
}

// ── Node with a full model matrix (bone-attached props) ──────────────────────
void API_drawNodeMat(int meshIdx, const float* M_, const float* V, const float* P, const FrustumPlane* frustum) {
    if(meshIdx<0||meshIdx>=gMeshCount) return;
    Mesh* m=&gMeshes[meshIdx];
    GLuint vbo=(m->dynVBO && m->skinVerts)?m->dynVBO:m->vbo;
    if(!vbo||!m->vertCount) return;
    const float lx=(m->aabbMin.x+m->aabbMax.x)*0.5f, ly=(m->aabbMin.y+m->aabbMax.y)*0.5f, lz=(m->aabbMin.z+m->aabbMax.z)*0.5f;
    const float wx=M_[0]*lx+M_[4]*ly+M_[8]*lz+M_[12], wy=M_[1]*lx+M_[5]*ly+M_[9]*lz+M_[13], wz=M_[2]*lx+M_[6]*ly+M_[10]*lz+M_[14];
    // Culling sphere from L1 norms (a conservative upper bound of the true length): no sqrt per node per frame.
    float sc=0.f;
    for(int c=0;c<3;c++){ float l=fabsf(M_[c*4])+fabsf(M_[c*4+1])+fabsf(M_[c*4+2]); if(l>sc) sc=l; }
    const float ex=m->aabbMax.x-m->aabbMin.x, ey=m->aabbMax.y-m->aabbMin.y, ez=m->aabbMax.z-m->aabbMin.z;
    if(frustum && !API_sphereInFrustum(frustum,wx,wy,wz,0.5f*(ex+ey+ez)*sc+0.2f)) return;
    float VM[16],MVP[16]; matMul(VM,V,M_); matMul(MVP,P,VM);
    GL_CALL(glUniformMatrix4fv(API_loc_uMVP,  1,GL_FALSE,MVP));
    GL_CALL(glUniformMatrix4fv(API_loc_uModel,1,GL_FALSE,M_));
    if(API_loc_uTint>=0) GL_CALL(glUniform4f(API_loc_uTint,0,0,0,0));
    bindVBOAttribs(vbo);
    for(int pi=0;pi<m->partCount;pi++){
        MeshPart& mp=m->parts[pi]; if(!mp.count) continue;
        const bool hasMat=(mp.mat>=0&&mp.mat<m->matCount);
        GLuint tex=(hasMat&&m->mats[mp.mat].tex)?m->mats[mp.mat].tex:API_gWhiteTex;
        GL_BindTexture(GL_TEXTURE_2D,tex);
        GL_DrawArrays(GL_TRIANGLES,mp.start,mp.count);
    }
}

// ── Single node ───────────────────────────────────────────────────────────────
void API_drawNode(int meshIdx,
                  float posX,float posY,float posZ,
                  float rotYDeg,
                  float scaleX,float scaleY,float scaleZ,
                  int hp,
                  const float* VP,const float* V,const float* P,
                  const FrustumPlane* frustum,
                  GLuint overrideVBO,
                  const float* gpuBones, int gpuBoneVecs,
                  const float* outlineRGBW)
{
    if(meshIdx<0||meshIdx>=gMeshCount) return;
    Mesh* m=&gMeshes[meshIdx];
    GLuint drawVBO = overrideVBO ? overrideVBO
                                  : ((m->dynVBO && m->skinVerts) ? m->dynVBO : m->vbo);
    if(!drawVBO||!m->vertCount) return;
    // Frustum cull
    float cx=(m->aabbMin.x+m->aabbMax.x)*0.5f*scaleX+posX;
    float cy=(m->aabbMin.y+m->aabbMax.y)*0.5f*scaleY+posY;
    float cz=(m->aabbMin.z+m->aabbMax.z)*0.5f*scaleZ+posZ;
    float ex=(m->aabbMax.x-m->aabbMin.x)*scaleX;
    float ey=(m->aabbMax.y-m->aabbMin.y)*scaleY;
    float ez=(m->aabbMax.z-m->aabbMin.z)*scaleZ;
    float cullR=(fabsf(ex)+fabsf(ey)+fabsf(ez))*0.5f+0.2f;      // L1 bound of the half-diagonal: conservative, no sqrt
    bool inFrustum = API_sphereInFrustum(frustum,cx,cy,cz,cullR);
    {
        // One-shot per mesh index — tells us definitively whether a
        // specific static prop (e.g. the house) is being culled, and
        // shows the computed AABB-derived sphere so a degenerate/garbage
        // bounding box (root cause) is visible directly in the log rather
        // than guessed at.
        static bool loggedMesh[512] = {};
        if (meshIdx >= 0 && meshIdx < 512 && !loggedMesh[meshIdx]) {
            loggedMesh[meshIdx] = true;
            LOGI("[DrawNode] mesh=%d pos=(%.1f,%.1f,%.1f) aabbMin=(%.2f,%.2f,%.2f) aabbMax=(%.2f,%.2f,%.2f) "
                 "cullCenter=(%.1f,%.1f,%.1f) cullR=%.2f inFrustum=%s",
                 meshIdx, posX, posY, posZ,
                 m->aabbMin.x, m->aabbMin.y, m->aabbMin.z,
                 m->aabbMax.x, m->aabbMax.y, m->aabbMax.z,
                 cx, cy, cz, cullR, inFrustum ? "YES" : "NO — CULLED");
        }
    }
    if(!inFrustum) return;
    // Model matrix
    float T[16],Ry[16],S[16],TRy[16],M_[16],VM[16],MVP[16];
    matTranslate(T,posX,posY,posZ);
    matRotateY(Ry,rotYDeg*(3.14159f/180.f));
    matScale3(S,scaleX,scaleY,scaleZ);
    matMul(TRy,T,Ry); matMul(M_,TRy,S);
    matMul(VM,V,M_); matMul(MVP,P,VM);
    GL_CALL(glUniformMatrix4fv(API_loc_uMVP,  1,GL_FALSE,MVP));
    GL_CALL(glUniformMatrix4fv(API_loc_uModel,1,GL_FALSE,M_));
    if(API_loc_uTint>=0){
        // No damage / low-HP colour overlay any more: characters are drawn with their
        // own textures at every HP value. (This used to blend the mesh toward red as
        // `hp` dropped — up to 45% — which is now removed on request. `isEnemy` and
        // `hp` stay in the signature so callers don't change; a future hit-flash or
        // team colour can be added here.)
        (void)hp;
        GL_CALL(glUniform4f(API_loc_uTint, 0, 0, 0, 0));
    }
    // GPU skinning: shared static skin VBO + bone uniforms instead of the
    // CPU-skinned per-node buffer.
    const bool gpu = gpuBones && gpuBoneVecs > 0 && gGpuSkinAvail && gGpuSkinEnabled && ensureSkinVBO(*m);
    if (gpu) {
        bindSkinAttribs(m->skinVBO);
        glUniform1f(gLocSkinned, 1.f);
        glUniform4fv(gLocBones, gpuBoneVecs, gpuBones);
    } else {
        bindVBOAttribs(drawVBO);
    }
    if (gpu && m->skinIBO) glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->skinIBO);
    float curCut = 0.01f; bool curDouble = false;
    for(int pi=0;pi<m->partCount;pi++){
        MeshPart& mp=m->parts[pi]; if(!mp.count) continue;
        const bool hasMat = (mp.mat>=0&&mp.mat<m->matCount);
        GLuint tex=(hasMat&&m->mats[mp.mat].tex)?m->mats[mp.mat].tex:API_gWhiteTex;
        // Per-material alpha test + double-sided (hair, lashes, cloth from glTF).
        float cut = (hasMat && m->mats[mp.mat].alphaCut > 0.f) ? m->mats[mp.mat].alphaCut : 0.01f;
        bool  dbl = hasMat && m->mats[mp.mat].doubleSided;
        if (cut != curCut && gLocAlphaCut >= 0) { glUniform1f(gLocAlphaCut, cut); curCut = cut; }
        if (dbl != curDouble) { if (dbl) glDisable(GL_CULL_FACE); else glEnable(GL_CULL_FACE); curDouble = dbl; }
        GL_BindTexture(GL_TEXTURE_2D,tex);
        if (gpu && m->skinIBO)
            (Prof::countDraw(GL_TRIANGLES, mp.count), glDrawElements(GL_TRIANGLES, mp.count, GL_UNSIGNED_SHORT, (const void*)((size_t)mp.start * sizeof(uint16_t))));
        else
            GL_DrawArrays(GL_TRIANGLES,mp.start,mp.count);
    }
    if (curCut != 0.01f && gLocAlphaCut >= 0) glUniform1f(gLocAlphaCut, 0.01f);
    if (curDouble) glEnable(GL_CULL_FACE);
    // Outline: the same mesh again with every vertex pushed out along its normal, FRONT faces culled and one flat colour, so only the rim
    // of the grown back side shows around the silhouette. Same skin, same matrices; the shell is hidden behind the mesh by the depth test.
    if (outlineRGBW && outlineRGBW[3] > 0.f && gLocOutline >= 0 && API_loc_uTint >= 0) {
        // OutlineWidth is a share of the screen height in percent: 0.3 = a line ~2 px thick on a 720p screen. Equal pixels in x and y: x is scaled by 1/aspect (P[5]/P[0]).
        const float offY = outlineRGBW[3] * 0.02f;
        glUniform2f(gLocOutline, offY * P[0] / P[5], offY);
        glUniform4f(API_loc_uTint, outlineRGBW[0], outlineRGBW[1], outlineRGBW[2], 1.f);
        glCullFace(GL_FRONT);
        glEnable(GL_CULL_FACE);
        GL_BindTexture(GL_TEXTURE_2D, API_gWhiteTex);
        for(int pi=0;pi<m->partCount;pi++){
            MeshPart& mp=m->parts[pi]; if(!mp.count) continue;
            const bool hasMat = (mp.mat>=0&&mp.mat<m->matCount);
            if (hasMat && m->mats[mp.mat].doubleSided) continue;       // hair / lashes: no shell
            if (gpu && m->skinIBO)
                glDrawElements(GL_TRIANGLES, mp.count, GL_UNSIGNED_SHORT, (const void*)((size_t)mp.start * sizeof(uint16_t)));
            else
                GL_DrawArrays(GL_TRIANGLES,mp.start,mp.count);
        }
        glCullFace(GL_BACK);
        glUniform2f(gLocOutline, 0.f, 0.f);
        glUniform4f(API_loc_uTint, 0, 0, 0, 0);
    }
    if (gpu) {   // leave the shared state as static meshes expect it
        if (m->skinIBO) glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        glUniform1f(gLocSkinned, 0.f);
        glDisableVertexAttribArray(gLocJoints);
        glDisableVertexAttribArray(gLocWeights);
    }
}


