// =============================================================================
// render/ObjLoader.cpp  -  OBJ mesh loading
// (split out of the old render/*.cpp; shared state: RenderInternal.h, public API: RenderAPI.h)
// =============================================================================
#include "render/RenderInternal.h"


// =============================================================================
// OBJ mesh loader
// =============================================================================
int API_loadOBJMesh(const char* file) {
    if (gMeshCount >= MAX_MESHES) { LOGE("MAX_MESHES"); return -1; }

    // ── In-session dedup: same file already parsed this run ──────────────────
    for (int i = 0; i < gMeshCount; i++)
        if (!strcmp(gMeshes[i].file, file)) return i;

    Mesh* m = &gMeshes[gMeshCount];
    memset(m, 0, sizeof(Mesh));
    strncpy(m->file, file, 127);

    // ── AssetCache disk hit: parsed vertex data from a previous launch ────────
    // On a cache hit we skip every AAssetManager_open, every sscanf, and every
    // stbi decode.  The VBO is re-uploaded from the cached GPUVert array.
    if (AssetCache_hasMesh(file)) {
        CachedMesh cm;
        if (AssetCache_loadMesh(file, &cm)) {
            // Restore materials (textures re-loaded through TextureCache)
            m->matCount  = cm.matCount  < MAX_MESH_MATS  ? cm.matCount  : MAX_MESH_MATS;
            m->partCount = cm.partCount < MAX_MESH_PARTS ? cm.partCount : MAX_MESH_PARTS;
            for (int i = 0; i < m->matCount; i++) {
                // texFile stores the bare filename (e.g. "soldier.png").
                // Copy to mats[].name (max 63 chars) and load through TextureCache.
                // API_loadTexture strips path separators then calls TEXTURES.load(bare),
                // which uses the bare name as the AssetCache key — so disk lookup matches.
                strncpy(m->mats[i].name, cm.mats[i].texFile, 63);
                m->mats[i].name[63] = '\0';
                m->mats[i].tex = m->mats[i].name[0]
                    ? API_loadTexture(m->mats[i].name)
                    : 0;
                if (m->mats[i].name[0] && !m->mats[i].tex)
                    LOGE("OBJ cache: tex load failed for mat[%d]='%s'", i, m->mats[i].name);
            }
            for (int i = 0; i < m->partCount; i++) {
                m->parts[i].start = cm.parts[i].start;
                m->parts[i].count = cm.parts[i].count;
                m->parts[i].mat   = cm.parts[i].matIndex;
            }
            m->vertCount = cm.vertCount;

            // Collision geometry from cached verts
            m->triCount = cm.vertCount / 3;
            m->ctris    = MM_ALLOC_T(TDWorld::ColTri, m->triCount);
            using V3 = TDWorld::Vector3;
            for (int i = 0; i < m->triCount; i++)
                m->ctris[i] = {
                    {cm.verts[i*3+0].x, cm.verts[i*3+0].y, cm.verts[i*3+0].z},
                    {cm.verts[i*3+1].x, cm.verts[i*3+1].y, cm.verts[i*3+1].z},
                    {cm.verts[i*3+2].x, cm.verts[i*3+2].y, cm.verts[i*3+2].z}};

            // AABB
            m->aabbMin = m->aabbMax = {cm.verts[0].x, cm.verts[0].y, cm.verts[0].z};
            for (int i = 1; i < cm.vertCount; i++) {
                if (cm.verts[i].x < m->aabbMin.x) m->aabbMin.x = cm.verts[i].x;
                if (cm.verts[i].y < m->aabbMin.y) m->aabbMin.y = cm.verts[i].y;
                if (cm.verts[i].z < m->aabbMin.z) m->aabbMin.z = cm.verts[i].z;
                if (cm.verts[i].x > m->aabbMax.x) m->aabbMax.x = cm.verts[i].x;
                if (cm.verts[i].y > m->aabbMax.y) m->aabbMax.y = cm.verts[i].y;
                if (cm.verts[i].z > m->aabbMax.z) m->aabbMax.z = cm.verts[i].z;
            }

            // CPU copy for batching
            m->cpuVerts = MM_ALLOC_T(GPUVert, cm.vertCount);
            for (int i = 0; i < cm.vertCount; i++) {
                m->cpuVerts[i] = {cm.verts[i].x,  cm.verts[i].y,  cm.verts[i].z,
                                  cm.verts[i].nx, cm.verts[i].ny, cm.verts[i].nz,
                                  cm.verts[i].u,  cm.verts[i].v};
            }

            // Upload VBO
            glGenBuffers(1, &m->vbo);
            glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
            glBufferData(GL_ARRAY_BUFFER, cm.vertCount * (int)sizeof(GPUVert),
                         m->cpuVerts, GL_STATIC_DRAW);
            glBindBuffer(GL_ARRAY_BUFFER, 0);

            AssetCache_freeMesh(&cm);
            LOGI("OBJ CACHE HIT '%s': %d verts", file, m->vertCount);
            return gMeshCount++;
        }
        // Cache file was corrupt — fall through to full parse
    }

    // ── Cache miss: parse OBJ from APK ───────────────────────────────────────
    AAsset* a = FileSystem::openAsset(file);
    if (!a) { LOGE("OBJ missing: '%s'", file); return -1; }
    int sz = (int)AAsset_getLength(a);
    if (sz == 0) { AAsset_close(a); return -1; }
    std::vector<char> objBuf(sz + 1);
    AAsset_read(a, objBuf.data(), sz);
    AAsset_close(a); a = nullptr;
    objBuf[sz] = '\0';
    const char* d = objBuf.data();

    m->partCount = 1; m->parts[0] = {0, 0, -1};
    stgPosN = stgUVN = stgNormN = stgVertN = 0;
    int curMat = -1;
    // Track actual texture filename per material (separate from material name)
    char matTexFiles[MAX_MESH_MATS][128];
    memset(matTexFiles, 0, sizeof(matTexFiles));
    char line[512]; int off = 0;
    while (off < sz) {
        int l = 0;
        while (off < sz && d[off] != '\n' && l < 511) line[l++] = d[off++];
        line[l] = 0; if (off < sz) off++;
        if (!strncmp(line, "v ",  2) && stgPosN  < STAGE_VERTS) {
            StgV3 v = {}; sscanf(line, "v %f %f %f", &v.x, &v.y, &v.z); stgPos[stgPosN++] = v;
        } else if (!strncmp(line, "vt ", 3) && stgUVN < STAGE_VERTS) {
            StgV2 uv = {}; sscanf(line, "vt %f %f", &uv.u, &uv.v); uv.v = 1.f - uv.v; stgUV[stgUVN++] = uv;
        } else if (!strncmp(line, "vn ", 3) && stgNormN < STAGE_VERTS) {
            StgV3 n = {0,1,0}; sscanf(line, "vn %f %f %f", &n.x, &n.y, &n.z); stgNorm[stgNormN++] = n;
        } else if (!strncmp(line, "mtllib ", 7)) {
            char mf[128]; sscanf(line+7, "%127s", mf);
            AAsset* ma = FileSystem::openAsset(mf);
            if (ma) {
                int ms = (int)AAsset_getLength(ma);
                std::vector<char> mtlBuf(ms + 1);
                AAsset_read(ma, mtlBuf.data(), ms);
                AAsset_close(ma); ma = nullptr;
                mtlBuf[ms] = '\0';
                const char* md = mtlBuf.data();
                int mo = 0;
                char ml[512]; int cur = -1;
                while (mo < ms) {
                    int k = 0;
                    while (mo < ms && md[mo] != '\n' && k < 511) ml[k++] = md[mo++];
                    ml[k] = 0; if (mo < ms) mo++;
                    if (!strncmp(ml, "newmtl ", 7) && m->matCount < MAX_MESH_MATS) {
                        sscanf(ml+7, "%63s", m->mats[m->matCount].name);
                        m->mats[m->matCount].tex = 0; cur = m->matCount++;
                    } else if ((!strncmp(ml,"map_Kd ",7) || !strncmp(ml,"map_kd ",7)) && cur >= 0) {
                        char tf[128]; sscanf(ml+7, "%127s", tf);
                        m->mats[cur].tex = API_loadTexture(tf);
                        // Save bare tex filename for AssetCache persistence
                        const char* bare = tf;
                        for (const char* p2=tf; *p2; p2++)
                            if (*p2=='/'||*p2=='\\') bare=p2+1;
                        strncpy(matTexFiles[cur], bare, 127);
                        matTexFiles[cur][127] = '\0';
                    }
                }
                if (ma) AAsset_close(ma);  // already closed after AAsset_read
            }
        } else if (!strncmp(line, "usemtl ", 7)) {
            char mn[64]; sscanf(line+7, "%63s", mn); int found = -1;
            for (int i = 0; i < m->matCount; i++) if (!strcmp(m->mats[i].name, mn)) { found = i; break; }
            curMat = found;
            if (m->parts[m->partCount-1].count > 0 && m->partCount < MAX_MESH_PARTS)
                m->parts[m->partCount++] = {stgVertN, 0, curMat};
            else m->parts[m->partCount-1].mat = curMat;
        } else if (line[0] == 'f' && (line[1] == ' ' || line[1] == '\t')) {
            int vi[4]={}, ti[4]={}, ni[4]={}, fc=0;
            int r = sscanf(line, "f %d/%d/%d %d/%d/%d %d/%d/%d %d/%d/%d",
                           &vi[0],&ti[0],&ni[0],&vi[1],&ti[1],&ni[1],
                           &vi[2],&ti[2],&ni[2],&vi[3],&ti[3],&ni[3]);
            if (r >= 9) fc = (r >= 12) ? 4 : 3;
            if (!fc) {
                r = sscanf(line, "f %d//%d %d//%d %d//%d %d//%d",
                           &vi[0],&ni[0],&vi[1],&ni[1],&vi[2],&ni[2],&vi[3],&ni[3]);
                if (r >= 6) fc = (r >= 8) ? 4 : 3;
            }
            if (!fc) { r = sscanf(line, "f %d %d %d %d", &vi[0],&vi[1],&vi[2],&vi[3]); if (r >= 3) fc = (r >= 4) ? 4 : 3; }
            for (int tri = 0; tri < fc-2 && stgVertN+3 <= STAGE_FACES; tri++) {
                int fan[3] = {0, tri+1, tri+2};
                for (int k = 0; k < 3; k++) {
                    int idx = fan[k]; GPUVert gv = {};
                    int pi = vi[idx]-1, ui = ti[idx]-1, ni_ = ni[idx]-1;
                    if (pi >= 0 && pi < stgPosN)   { gv.x=stgPos[pi].x; gv.y=stgPos[pi].y; gv.z=stgPos[pi].z; }
                    if (ni_ >= 0 && ni_ < stgNormN) { gv.nx=stgNorm[ni_].x; gv.ny=stgNorm[ni_].y; gv.nz=stgNorm[ni_].z; }
                    else gv.ny = 1.f;
                    if (ui >= 0 && ui < stgUVN)     { gv.u=stgUV[ui].u; gv.v=stgUV[ui].v; }
                    stgVert[stgVertN++] = gv;
                    m->parts[m->partCount-1].count++;
                }
            }
        }
    }
    if (stgVertN == 0) { LOGE("ZERO verts '%s'", file); return -1; }

    // Ground-pin
    float minY = stgVert[0].y;
    for (int i = 1; i < stgVertN; i++) if (stgVert[i].y < minY) minY = stgVert[i].y;
    for (int i = 0; i < stgVertN; i++) stgVert[i].y -= minY;

    // Collision tris
    m->triCount = stgVertN / 3;
    m->ctris = MM_ALLOC_T(TDWorld::ColTri, m->triCount);
    using V3 = TDWorld::Vector3;
    for (int i = 0; i < m->triCount; i++)
        m->ctris[i] = {{stgVert[i*3+0].x,stgVert[i*3+0].y,stgVert[i*3+0].z},
                       {stgVert[i*3+1].x,stgVert[i*3+1].y,stgVert[i*3+1].z},
                       {stgVert[i*3+2].x,stgVert[i*3+2].y,stgVert[i*3+2].z}};

    // AABB
    m->aabbMin = m->aabbMax = {stgVert[0].x, stgVert[0].y, stgVert[0].z};
    for (int i = 1; i < stgVertN; i++) {
        if (stgVert[i].x < m->aabbMin.x) m->aabbMin.x = stgVert[i].x;
        if (stgVert[i].y < m->aabbMin.y) m->aabbMin.y = stgVert[i].y;
        if (stgVert[i].z < m->aabbMin.z) m->aabbMin.z = stgVert[i].z;
        if (stgVert[i].x > m->aabbMax.x) m->aabbMax.x = stgVert[i].x;
        if (stgVert[i].y > m->aabbMax.y) m->aabbMax.y = stgVert[i].y;
        if (stgVert[i].z > m->aabbMax.z) m->aabbMax.z = stgVert[i].z;
    }

    // CPU copy for batching
    m->cpuVerts = MM_ALLOC_T(GPUVert, stgVertN);
    memcpy(m->cpuVerts, stgVert, stgVertN * sizeof(GPUVert));

    // Upload VBO
    glGenBuffers(1, &m->vbo); glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
    glBufferData(GL_ARRAY_BUFFER, stgVertN * (int)sizeof(GPUVert), stgVert, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    m->vertCount = stgVertN;

    // ── Persist to disk so next launch hits cache ─────────────────────────────
    {
        CachedMesh cm;
        cm.vertCount     = stgVertN;
        cm.skinVertCount = 0;
        cm.partCount     = m->partCount;
        cm.matCount      = m->matCount;
        // Temporary arrays from MM_ALLOC — freed immediately after save
        CachedVert*     cv   = MM_ALLOC_T(CachedVert,     stgVertN);
        CachedMeshPart* cp   = MM_ALLOC_T(CachedMeshPart, m->partCount);
        CachedMat*      cmat = MM_ALLOC_T(CachedMat,      m->matCount > 0 ? m->matCount : 1);
        if (!cv || !cp || !cmat) {
            MM_FREE(cv); MM_FREE(cp); MM_FREE(cmat);
            LOGE("OOM saving mesh cache for '%s'", file);
        } else {
            for (int i = 0; i < stgVertN; i++)
                cv[i] = {stgVert[i].x, stgVert[i].y, stgVert[i].z,
                         stgVert[i].nx,stgVert[i].ny,stgVert[i].nz,
                         stgVert[i].u, stgVert[i].v};
            for (int i = 0; i < m->partCount; i++)
                cp[i] = {m->parts[i].start, m->parts[i].count, m->parts[i].mat};
            for (int i = 0; i < m->matCount; i++) {
                memset(&cmat[i], 0, sizeof(CachedMat));
                // mats[i].name = material name (e.g. "Material.001")
                // We need the TEXTURE filename — store it separately in matTexFiles[]
                strncpy(cmat[i].texFile, matTexFiles[i], 127);
                cmat[i].texFile[127] = '\0';
                cmat[i].texId = 0;
            }
            cm.verts=cv; cm.skinVerts=nullptr; cm.parts=cp; cm.mats=cmat;
            AssetCache_saveMesh(file, &cm);
            MM_FREE(cv); MM_FREE(cp); MM_FREE(cmat);
        }
    }

    LOGI("OBJ '%s': %d verts (parsed + cached)", file, stgVertN);
    return gMeshCount++;
}

