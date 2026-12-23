#pragma once
#include <GLES2/gl2.h>
#include <functional>
#include <cmath>

// ── Renderer3D ────────────────────────────────────────────────────────────────
// Manages the 3D rendering pass that happens BEFORE UI.
//
// Pipeline order every frame:
//   ┌──────────────────────────────────┐
//   │  1. Renderer3D::beginScene()     │  ← enable depth test, set 3D matrices
//   │  2. onRenderScene() callback     │  ← app draws 3D geometry here
//   │  3. Renderer3D::endScene()       │  ← flush 3D, disable depth test
//   │  4. UISystem renders layers      │  ← UI ignores depth, draws on top
//   │  5. gBatch.flush() / swap        │
//   └──────────────────────────────────┘
//
// The 3D renderer is decoupled from UI.  The app provides scene content
// via the onRenderScene callback.
// ─────────────────────────────────────────────────────────────────────────────

struct Mat4 {
    float m[16] = {};

    static Mat4 identity() {
        Mat4 r; r.m[0]=r.m[5]=r.m[10]=r.m[15]=1.f; return r;
    }

    static Mat4 perspective(float fovY, float aspect, float zNear, float zFar) {
        float f = 1.f / tanf(fovY * 0.5f);
        Mat4 r = {};
        r.m[0]  = f / aspect;
        r.m[5]  = f;
        r.m[10] = (zFar + zNear) / (zNear - zFar);
        r.m[11] = -1.f;
        r.m[14] = (2.f * zFar * zNear) / (zNear - zFar);
        return r;
    }

    static Mat4 lookAt(float ex,float ey,float ez,
                        float cx,float cy,float cz,
                        float ux,float uy,float uz) {
        float fx=cx-ex, fy=cy-ey, fz=cz-ez;
        float fl=sqrtf(fx*fx+fy*fy+fz*fz);
        fx/=fl; fy/=fl; fz/=fl;
        float rx=uy*fz-uz*fy, ry=uz*fx-ux*fz, rz=ux*fy-uy*fx;
        float rl=sqrtf(rx*rx+ry*ry+rz*rz);
        rx/=rl; ry/=rl; rz/=rl;
        float upx=fy*rz-fz*ry, upy=fz*rx-fx*rz, upz=fx*ry-fy*rx;
        Mat4 r = {};
        r.m[0]=rx;  r.m[4]=ry;  r.m[8]=rz;  r.m[12]=-(rx*ex+ry*ey+rz*ez);
        r.m[1]=upx; r.m[5]=upy; r.m[9]=upz; r.m[13]=-(upx*ex+upy*ey+upz*ez);
        r.m[2]=-fx; r.m[6]=-fy; r.m[10]=-fz;r.m[14]= (fx*ex+fy*ey+fz*ez);
        r.m[15]=1.f;
        return r;
    }
};

struct RenderCamera {      // the eye / at / up / fov the renderer uses (the Camera3D NODE is in nodes/Nodes.h)
    float eyeX=0,eyeY=2,eyeZ=5;
    float atX=0, atY=0, atZ=0;
    float upX=0, upY=1, upZ=0;
    float fovY      = 60.f * 3.14159f / 180.f;
    float zNear     = 0.1f;
    float zFar      = 1000.f;
};

class Renderer3D {
public:
    static Renderer3D& get() { static Renderer3D inst; return inst; }

    // ── Camera & projection ───────────────────────────────────────
    RenderCamera camera;
    Mat4 projMatrix, viewMatrix;

    void updateMatrices(float aspectRatio) {
        projMatrix = Mat4::perspective(camera.fovY, aspectRatio,
                                        camera.zNear, camera.zFar);
        viewMatrix = Mat4::lookAt(camera.eyeX, camera.eyeY, camera.eyeZ,
                                   camera.atX,  camera.atY,  camera.atZ,
                                   camera.upX,  camera.upY,  camera.upZ);
    }

    // ── Scene callback ────────────────────────────────────────────
    // App sets this to draw 3D geometry.
    // Called between beginScene() and endScene().
    std::function<void()> onRenderScene;

    // ── Render pass ───────────────────────────────────────────────
    void render(float screenW, float screenH) {
        if(!active || !onRenderScene) return;

        updateMatrices(screenW / screenH);
        beginScene();
        onRenderScene();
        endScene();
    }

    // ── Visibility ────────────────────────────────────────────────
    bool active = true;
    void setActive(bool a) { active = a; }

    // ── GL State management ───────────────────────────────────────
    // beginScene: set 3D state (depth write, no blending for opaque pass)
    void beginScene() {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);

        // Disable blend for opaque 3D geometry (alpha tested later)
        glDisable(GL_BLEND);

        // Optional: face culling (saves ~30% fragment work on complex meshes)
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
    }

    // endScene: restore UI-friendly state
    // The UI renderer (Batch) expects:
    //   - depth test OFF (UI draws on top regardless of 3D depth)
    //   - blend ON (alpha compositing)
    //   - no face culling
    void endScene() {
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDisable(GL_CULL_FACE);
    }

    // Uniform helpers (use these in your onRenderScene callback)
    void setUniformMat4(GLuint prog, const char* name, const Mat4& m) {
        GLint loc = glGetUniformLocation(prog, name);
        if(loc >= 0) glUniformMatrix4fv(loc, 1, GL_FALSE, m.m);
    }
    void bindMVP(GLuint prog, const Mat4& model) {
        // Caller passes the model matrix; we combine with stored proj/view
        Mat4 mv = multiply(viewMatrix, model);
        Mat4 mvp = multiply(projMatrix, mv);
        setUniformMat4(prog, "uMVP", mvp);
    }

private:
    Mat4 multiply(const Mat4& a, const Mat4& b) {
        Mat4 r;
        for(int row=0;row<4;row++)
          for(int col=0;col<4;col++)
            for(int k=0;k<4;k++)
              r.m[col*4+row] += a.m[k*4+row] * b.m[col*4+k];
        return r;
    }
};

#define RENDERER3D Renderer3D::get()
