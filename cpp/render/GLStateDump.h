// File: render/GLStateDump.h
#pragma once

#define TAG "GL_DUMP"
#include "foundation/Log.h"
#include "io/FileSystem.h"
#include <cstdio>
#include <cerrno>
#include <cstring>
#include <jni.h>
#include <GLES3/gl3.h>
#include <GLES3/gl31.h>   // glGetTexLevelParameteriv (core since GLES 3.1; both test devices report ES 3.2)

// Declared/set in app/AndroidEntry.cpp — same globals the engine externs this way.
extern JavaVM* gJVM;
extern jobject gActivity;

// Fires once, after the LAST checkpoint's dump is written, so the whole
// log is complete before we hand it off. Reuses the exact
// AttachCurrentThread → GetObjectClass → GetMethodID → CallVoidMethod
// pattern already used by showAndroidKeyboard()/hideAndroidKeyboard() in
// app/AndroidEntry.cpp, calling MainActivity.shareDebugLog(String) — no adb, no PC,
// no extra permissions on the person holding the device: it just pops
// Android's native "Share via..." sheet.
static void shareLogViaAndroid(const char* path) {
    if (!gJVM || !gActivity) {
        LOGE("shareLogViaAndroid: gJVM/gActivity not ready, skipping auto-share");
        return;
    }
    JNIEnv* env = nullptr;
    gJVM->AttachCurrentThread((void**)&env, nullptr);
    if (!env) return;
    jclass cls = env->GetObjectClass(gActivity);
    jmethodID mid = env->GetMethodID(cls, "shareDebugLog", "(Ljava/lang/String;)V");
    if (mid) {
        jstring jpath = env->NewStringUTF(path);
        env->CallVoidMethod(gActivity, mid, jpath);
        env->DeleteLocalRef(jpath);
    } else {
        LOGE("shareLogViaAndroid: shareDebugLog(String) not found on Activity");
    }
    env->DeleteLocalRef(cls);
}

static void dump3DState(const char* label)
{
    // Goes through FileSystem now — GL_Dump.log's real location
    // (/storage/emulated/0/GL_Dump.log) is declared once in
    // assets/manifest.json rather than hardcoded here.
    FILE* fp = FileSystem::openForAppend("res://GL_Dump.log");

    if (!fp) {
        LOGE("[GL_DUMP] Cannot open res://GL_Dump.log (see FileSystem log above for the reason)");
        return;
    }
    fprintf(fp, "\n\n");
    fprintf(fp, "########################################\n");
    fprintf(fp, "        %s\n", label);
    fprintf(fp, "########################################\n");

    fprintf(fp, "\n\n");
    fprintf(fp, "========================================\n");
    fprintf(fp, "          OpenGL ES 3D DUMP\n");
    fprintf(fp, "========================================\n");

    // ------------------------------------------------------------
    // GL INFORMATION
    // ------------------------------------------------------------

    const GLubyte* vendor =
        glGetString(GL_VENDOR);

    const GLubyte* renderer =
        glGetString(GL_RENDERER);

    const GLubyte* version =
        glGetString(GL_VERSION);

    const GLubyte* glsl =
        glGetString(GL_SHADING_LANGUAGE_VERSION);

    const GLubyte* extensions =
        glGetString(GL_EXTENSIONS);

    fprintf(fp, "\n------------ GL INFORMATION ------------\n");

    fprintf(fp, "Vendor   : %s\n",
            vendor ? (const char*)vendor : "(null)");

    fprintf(fp, "Renderer : %s\n",
            renderer ? (const char*)renderer : "(null)");

    fprintf(fp, "Version  : %s\n",
            version ? (const char*)version : "(null)");

    fprintf(fp, "GLSL     : %s\n",
            glsl ? (const char*)glsl : "(null)");

    // ------------------------------------------------------------
    // VIEWPORT
    // ------------------------------------------------------------

    GLint viewport[4] = {0, 0, 0, 0};

    glGetIntegerv(GL_VIEWPORT, viewport);

    fprintf(fp, "\n------------ VIEWPORT ---------------\n");

    fprintf(fp,
            "Viewport: x=%d y=%d width=%d height=%d\n",
            viewport[0],
            viewport[1],
            viewport[2],
            viewport[3]);

    // ------------------------------------------------------------
    // FRAMEBUFFER
    // ------------------------------------------------------------

    GLint framebuffer = 0;

    glGetIntegerv(
        GL_FRAMEBUFFER_BINDING,
        &framebuffer
    );

    GLenum framebufferStatus =
        glCheckFramebufferStatus(GL_FRAMEBUFFER);

    fprintf(fp, "\n------------ FRAMEBUFFER ------------\n");

    fprintf(fp,
            "Framebuffer binding: %d\n",
            framebuffer);

    fprintf(fp,
            "Framebuffer status : 0x%04X\n",
            framebufferStatus);

    if (framebufferStatus == GL_FRAMEBUFFER_COMPLETE)
        fprintf(fp, "Framebuffer        : COMPLETE\n");
    else
        fprintf(fp, "Framebuffer        : NOT COMPLETE\n");

    // ------------------------------------------------------------
    // DEPTH BUFFER
    // ------------------------------------------------------------

    GLint depthBits = 0;
    GLint stencilBits = 0;

    glGetIntegerv(
        GL_DEPTH_BITS,
        &depthBits
    );

    glGetIntegerv(
        GL_STENCIL_BITS,
        &stencilBits
    );

    fprintf(fp, "\n------------ DEPTH/STENCIL ----------\n");

    fprintf(fp,
            "Depth bits   : %d\n",
            depthBits);

    fprintf(fp,
            "Stencil bits : %d\n",
            stencilBits);

    // ------------------------------------------------------------
    // DEPTH STATE
    // ------------------------------------------------------------

    GLboolean depthTest =
        glIsEnabled(GL_DEPTH_TEST);

    GLboolean depthMask = GL_FALSE;

    glGetBooleanv(
        GL_DEPTH_WRITEMASK,
        &depthMask
    );

    GLint depthFunc = 0;

    glGetIntegerv(
        GL_DEPTH_FUNC,
        &depthFunc
    );

    fprintf(fp, "\n------------ DEPTH STATE ------------\n");

    fprintf(fp,
            "Depth test : %s\n",
            depthTest ? "ON" : "OFF");

    fprintf(fp,
            "Depth mask : %s\n",
            depthMask ? "TRUE" : "FALSE");

    fprintf(fp,
            "Depth func : 0x%04X\n",
            depthFunc);

    // ------------------------------------------------------------
    // BLENDING
    // ------------------------------------------------------------

    GLboolean blend =
        glIsEnabled(GL_BLEND);

    GLint blendSrcRGB = 0;
    GLint blendDstRGB = 0;
    GLint blendSrcAlpha = 0;
    GLint blendDstAlpha = 0;

    glGetIntegerv(
        GL_BLEND_SRC_RGB,
        &blendSrcRGB
    );

    glGetIntegerv(
        GL_BLEND_DST_RGB,
        &blendDstRGB
    );

    glGetIntegerv(
        GL_BLEND_SRC_ALPHA,
        &blendSrcAlpha
    );

    glGetIntegerv(
        GL_BLEND_DST_ALPHA,
        &blendDstAlpha
    );

    fprintf(fp, "\n------------ BLEND STATE ------------\n");

    fprintf(fp,
            "Blend       : %s\n",
            blend ? "ON" : "OFF");

    fprintf(fp,
            "Src RGB     : 0x%04X\n",
            blendSrcRGB);

    fprintf(fp,
            "Dst RGB     : 0x%04X\n",
            blendDstRGB);

    fprintf(fp,
            "Src Alpha   : 0x%04X\n",
            blendSrcAlpha);

    fprintf(fp,
            "Dst Alpha   : 0x%04X\n",
            blendDstAlpha);

    // ------------------------------------------------------------
    // CULLING
    // ------------------------------------------------------------

    GLboolean cull =
        glIsEnabled(GL_CULL_FACE);

    GLint cullMode = 0;
    GLint frontFace = 0;

    glGetIntegerv(
        GL_CULL_FACE_MODE,
        &cullMode
    );

    glGetIntegerv(
        GL_FRONT_FACE,
        &frontFace
    );

    fprintf(fp, "\n------------ CULL STATE -------------\n");

    fprintf(fp,
            "Cull        : %s\n",
            cull ? "ON" : "OFF");

    fprintf(fp,
            "Cull mode   : 0x%04X\n",
            cullMode);

    fprintf(fp,
            "Front face  : 0x%04X\n",
            frontFace);

    // ------------------------------------------------------------
    // SCISSOR
    // ------------------------------------------------------------

    GLboolean scissorEnabled =
        glIsEnabled(GL_SCISSOR_TEST);

    GLint scissor[4] = {0, 0, 0, 0};

    glGetIntegerv(
        GL_SCISSOR_BOX,
        scissor
    );

    fprintf(fp, "\n------------ SCISSOR STATE -----------\n");

    fprintf(fp,
            "Scissor test: %s\n",
            scissorEnabled ? "ON" : "OFF");

    fprintf(fp,
            "Scissor box : x=%d y=%d width=%d height=%d\n",
            scissor[0],
            scissor[1],
            scissor[2],
            scissor[3]);

    // ------------------------------------------------------------
    // COLOR MASK
    // ------------------------------------------------------------

    GLboolean colorMask[4] = {
        GL_FALSE,
        GL_FALSE,
        GL_FALSE,
        GL_FALSE
    };

    glGetBooleanv(
        GL_COLOR_WRITEMASK,
        colorMask
    );

    fprintf(fp, "\n------------ COLOR MASK -------------\n");

    fprintf(fp,
            "R=%s G=%s B=%s A=%s\n",
            colorMask[0] ? "ON" : "OFF",
            colorMask[1] ? "ON" : "OFF",
            colorMask[2] ? "ON" : "OFF",
            colorMask[3] ? "ON" : "OFF");

    // ------------------------------------------------------------
    // STENCIL
    // ------------------------------------------------------------

    GLboolean stencilTest =
        glIsEnabled(GL_STENCIL_TEST);

    fprintf(fp, "\n------------ STENCIL -----------------\n");

    fprintf(fp,
            "Stencil test: %s\n",
            stencilTest ? "ON" : "OFF");

    // ------------------------------------------------------------
    // POLYGON OFFSET
    // ------------------------------------------------------------

    GLboolean polygonOffset =
        glIsEnabled(GL_POLYGON_OFFSET_FILL);

    fprintf(fp, "\n------------ POLYGON OFFSET ----------\n");

    fprintf(fp,
            "Polygon offset fill: %s\n",
            polygonOffset ? "ON" : "OFF");

    // ------------------------------------------------------------
    // CURRENT PROGRAM
    // ------------------------------------------------------------

    GLint program = 0;

    glGetIntegerv(
        GL_CURRENT_PROGRAM,
        &program
    );

    fprintf(fp, "\n------------ PROGRAM ----------------\n");

    fprintf(fp,
            "Current program: %d\n",
            program);

    // ------------------------------------------------------------
    // NEW: SHADER LINK STATUS + KEY UNIFORM LOCATIONS
    // ------------------------------------------------------------
    // WHY THIS WAS MISSING: every field above (viewport, blend, cull,
    // depth, program ID) can be IDENTICAL on two GPUs while the shader
    // attached to that program ID still compiled/linked differently per
    // driver, or a uniform the code relies on got silently optimized out
    // (glGetUniformLocation returns -1, and glUniform*() on -1 is a
    // legal no-op per spec — so the value just never reaches the GPU,
    // with zero GL error). That is invisible to the checks above and is
    // the most common source of "renders fine on A, wrong color on B".
    if (program != 0) {
        GLint linkStatus = 0, validateStatus = 0;
        glGetProgramiv((GLuint)program, GL_LINK_STATUS, &linkStatus);
        glValidateProgram((GLuint)program);
        glGetProgramiv((GLuint)program, GL_VALIDATE_STATUS, &validateStatus);

        fprintf(fp, "\n------------ SHADER DIAGNOSTICS ------\n");
        fprintf(fp, "Link status     : %s\n", linkStatus ? "LINKED" : "*** LINK FAILED ***");
        fprintf(fp, "Validate status : %s\n", validateStatus ? "OK" : "*** VALIDATE FAILED ***");

        if (!linkStatus || !validateStatus) {
            char infoLog[1024];
            glGetProgramInfoLog((GLuint)program, sizeof(infoLog), nullptr, infoLog);
            fprintf(fp, "Info log        : %s\n", infoLog);
        }

        // Check the specific uniforms the scene/lighting shader depends on.
        // A location of -1 here (with no GL error anywhere else) is the
        // signature of "driver silently dropped this uniform".
        static const char* kUniformsToCheck[] = {
            "uMVP","uModel","uTex","uTint","uSunDir","uSunColor","uAmbient",
            "uExposure","uGamma","uFogColor","uFogDensity",
            "uLightVP","uShadowMap","uShadowStrength","uShadowBias","uShadowPCFRadius",
            nullptr
        };
        fprintf(fp, "Uniform locations (-1 = missing/optimized out by driver):\n");
        for (int i = 0; kUniformsToCheck[i]; ++i) {
            GLint loc = glGetUniformLocation((GLuint)program, kUniformsToCheck[i]);
            fprintf(fp, "  %-18s = %d%s\n", kUniformsToCheck[i], loc,
                    (loc < 0) ? "   <-- MISSING" : "");
        }
    }

    // ------------------------------------------------------------
    // VERTEX ARRAY / BUFFERS
    // ------------------------------------------------------------

    GLint vao = 0;
    GLint arrayBuffer = 0;
    GLint elementBuffer = 0;

    glGetIntegerv(
        GL_VERTEX_ARRAY_BINDING,
        &vao
    );

    glGetIntegerv(
        GL_ARRAY_BUFFER_BINDING,
        &arrayBuffer
    );

    glGetIntegerv(
        GL_ELEMENT_ARRAY_BUFFER_BINDING,
        &elementBuffer
    );

    fprintf(fp, "\n------------ BUFFERS ----------------\n");

    fprintf(fp,
            "VAO         : %d\n",
            vao);

    fprintf(fp,
            "Array buffer: %d\n",
            arrayBuffer);

    fprintf(fp,
            "Element buf : %d\n",
            elementBuffer);

    // ------------------------------------------------------------
    // NEW: VERTEX ATTRIBUTES aPos(0) / aNorm(1) / aUV(2)
    // ------------------------------------------------------------
    // WHY: the shader diagnostics above prove the program links fine and
    // every uniform resolves on both devices. That leaves per-vertex DATA
    // as the next unverified link — if aNorm or aUV isn't enabled, or is
    // reading from the wrong buffer/stride/offset on this driver, lighting
    // (vDiff/vSpec, both driven by aNorm) or texturing (driven by aUV)
    // silently goes wrong with zero GL error, which would explain a flat,
    // untextured, mislit character.
    fprintf(fp, "\n------------ VERTEX ATTRIBUTES -------\n");
    // FIX (this section previously misled the Adreno investigation): it read
    // GL slots 0/1/2 and LABELLED them aPos/aNorm/aUV. But attribute slots are
    // assigned per program (glBindAttribLocation / linker / cached program
    // binary), so slot 0 is not necessarily aPos. Worse, vertex-attrib state is
    // global in GLES2 and this runs between passes, so with program 0 (or after
    // the UI pass) slots 0-2 show the UI batch's leftovers (stride=56 = 14-float
    // Batch Vertex, not the 32-byte GPUVert). Now: resolve each name through the
    // CURRENT program and only report slots that program actually owns.
    static const char* kAttribNames[] = { "aPos", "aNorm", "aUV" };
    for (const char* name : kAttribNames) {
        GLint idx = (program != 0) ? glGetAttribLocation((GLuint)program, name) : -1;
        if (idx < 0) {
            fprintf(fp, "  %-6s (not an attribute of current program %d)\n", name, program);
            continue;
        }
        GLint enabled = 0, size = 0, type = 0, normalized = 0, stride = 0, boundBuf = 0;
        glGetVertexAttribiv((GLuint)idx, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &enabled);
        glGetVertexAttribiv((GLuint)idx, GL_VERTEX_ATTRIB_ARRAY_SIZE, &size);
        glGetVertexAttribiv((GLuint)idx, GL_VERTEX_ATTRIB_ARRAY_TYPE, &type);
        glGetVertexAttribiv((GLuint)idx, GL_VERTEX_ATTRIB_ARRAY_NORMALIZED, &normalized);
        glGetVertexAttribiv((GLuint)idx, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &stride);
        glGetVertexAttribiv((GLuint)idx, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &boundBuf);
        fprintf(fp,
                "  %-6s loc=%d enabled=%s size=%d type=0x%04X stride=%d boundBuffer=%d%s\n",
                name, idx, enabled ? "YES" : "NO", size, type, stride, boundBuf,
                (!enabled) ? "   <-- DISABLED" : (boundBuf == 0 ? "   <-- NO BUFFER BOUND" : ""));
    }

    // ------------------------------------------------------------
    // NEW: TEXTURE BOUND TO UNIT 0 (uTex — the character's diffuse map)
    // ------------------------------------------------------------
    {
        GLint activeTexUnit = 0, boundTex2D = 0;
        glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexUnit);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &boundTex2D);
        fprintf(fp, "\n------------ TEXTURE UNIT 0 ----------\n");
        fprintf(fp, "Active unit    : 0x%04X\n", activeTexUnit);
        fprintf(fp, "Bound 2D tex   : %d%s\n", boundTex2D,
                (boundTex2D == 0) ? "   <-- NO TEXTURE BOUND (white/default tex or missing)" : "");
        if (boundTex2D != 0) {
            GLint w = 0, h = 0, ifmt = 0;
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH,  &w);
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &ifmt);
            fprintf(fp, "Size           : %dx%d\n", w, h);
            fprintf(fp, "Internal format: 0x%04X\n", ifmt);
            if (w <= 0 || h <= 0)
                fprintf(fp, "  <-- ZERO-SIZE TEXTURE: decode/upload failed on this driver\n");

            GLint minF = 0, magF = 0, wrapS = 0, wrapT = 0;
            glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &minF);
            glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, &magF);
            glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, &wrapS);
            glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, &wrapT);
            fprintf(fp, "MinFilter=0x%04X MagFilter=0x%04X WrapS=0x%04X WrapT=0x%04X\n",
                    minF, magF, wrapS, wrapT);
            // Mipmap filters (LINEAR_MIPMAP_*, NEAREST_MIPMAP_*) need a complete
            // mip chain. On an NPOT texture some drivers silently sample garbage/
            // black/border color instead of erroring when the chain is incomplete.
            bool usesMipmap = (minF == GL_NEAREST_MIPMAP_NEAREST || minF == GL_NEAREST_MIPMAP_LINEAR ||
                               minF == GL_LINEAR_MIPMAP_NEAREST  || minF == GL_LINEAR_MIPMAP_LINEAR);
            if (usesMipmap) fprintf(fp, "  (mipmap filtering active — verify full mip chain was uploaded)\n");
        }
    }

    // ------------------------------------------------------------
    // NEW: ACTUAL RENDERED PIXELS — ground truth, no interpretation needed.
    // ------------------------------------------------------------
    // Everything above is STATE (what was configured). This is OUTPUT (what
    // the driver actually produced). Sampling a few pixels around screen
    // center tells us definitively whether the framebuffer itself holds a
    // flat/uniform color at this checkpoint, independent of every theory
    // about why — comparing this block between the two devices' final
    // ("07 - FINAL AFTER END_DRAW") dumps is the fastest way to confirm or
    // rule out "the GPU is outputting a solid color" vs. "the screenshot/
    // recording pipeline is the source of the artifact".
    {
        GLint vp[4] = {0,0,0,0};
        glGetIntegerv(GL_VIEWPORT, vp);
        if (vp[2] > 0 && vp[3] > 0) {
            fprintf(fp, "\n------------ SAMPLED FRAMEBUFFER PIXELS ----------\n");
            int cx = vp[0] + vp[2] / 2;
            int cy = vp[1] + vp[3] / 2;
            int offs[5][2] = {{0,0}, {-40,0}, {40,0}, {0,-40}, {0,40}};
            const char* names[5] = {"center","left","right","up","down"};
            for (int i = 0; i < 5; i++) {
                unsigned char px[4] = {0,0,0,0};
                int sx = cx + offs[i][0], sy = cy + offs[i][1];
                glReadPixels(sx, sy, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
                fprintf(fp, "  %-6s (%4d,%4d): R=%3d G=%3d B=%3d A=%3d\n",
                        names[i], sx, sy, px[0], px[1], px[2], px[3]);
            }
        }
    }

    // ------------------------------------------------------------
    // HARDWARE LIMITS
    // ------------------------------------------------------------

    GLint maxTextureSize = 0;
    GLint maxViewport[2] = {0, 0};
    GLint maxVertexAttribs = 0;
    GLint maxTextureUnits = 0;

    glGetIntegerv(
        GL_MAX_TEXTURE_SIZE,
        &maxTextureSize
    );

    glGetIntegerv(
        GL_MAX_VIEWPORT_DIMS,
        maxViewport
    );

    glGetIntegerv(
        GL_MAX_VERTEX_ATTRIBS,
        &maxVertexAttribs
    );

    glGetIntegerv(
        GL_MAX_TEXTURE_IMAGE_UNITS,
        &maxTextureUnits
    );

    fprintf(fp, "\n------------ GL LIMITS --------------\n");

    fprintf(fp,
            "Max texture size       : %d\n",
            maxTextureSize);

    fprintf(fp,
            "Max viewport           : %d x %d\n",
            maxViewport[0],
            maxViewport[1]);

    fprintf(fp,
            "Max vertex attributes  : %d\n",
            maxVertexAttribs);

    fprintf(fp,
            "Max texture units      : %d\n",
            maxTextureUnits);

    // ------------------------------------------------------------
    // CURRENT GL ERROR
    // ------------------------------------------------------------

    GLenum error = glGetError();

    fprintf(fp, "\n------------ GL ERROR ----------------\n");

    fprintf(fp,
            "glGetError(): 0x%04X\n",
            error);

    if (error == GL_NO_ERROR)
        fprintf(fp, "Status: NO ERROR\n");
    else if (error == GL_INVALID_ENUM)
        fprintf(fp, "Status: GL_INVALID_ENUM\n");
    else if (error == GL_INVALID_VALUE)
        fprintf(fp, "Status: GL_INVALID_VALUE\n");
    else if (error == GL_INVALID_OPERATION)
        fprintf(fp, "Status: GL_INVALID_OPERATION\n");
    else if (error == GL_INVALID_FRAMEBUFFER_OPERATION)
        fprintf(fp, "Status: GL_INVALID_FRAMEBUFFER_OPERATION\n");
    else if (error == GL_OUT_OF_MEMORY)
        fprintf(fp, "Status: GL_OUT_OF_MEMORY\n");
    else
        fprintf(fp, "Status: UNKNOWN ERROR\n");

    // ------------------------------------------------------------
    // EXTENSIONS
    // ------------------------------------------------------------

    fprintf(fp, "\n------------ EXTENSIONS -------------\n");

    if (extensions)
        fprintf(fp, "%s\n", (const char*)extensions);
    else
        fprintf(fp, "(null)\n");

    // ------------------------------------------------------------
    // END
    // ------------------------------------------------------------

    fprintf(fp, "\n========================================\n");
    fprintf(fp, "             END GL DUMP\n");
    fprintf(fp, "========================================\n");

    fflush(fp);
    fclose(fp);

    LOGE("[GL_DUMP] Written to res://GL_Dump.log\n");

    // Auto-share once the LAST checkpoint has been written, so the file
    // handed off is the complete 7-checkpoint log, not a partial one.
    if (strcmp(label, "07 - FINAL AFTER END_DRAW") == 0) {
        shareLogViaAndroid("/storage/emulated/0/GL_Dump.log");
    }
}