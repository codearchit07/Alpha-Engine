// backend/gl/GlesUiShaders.h — the UI "uber" shaders. VERBATIM copies of core/Batch.cpp's VS/FS (the legacy UI renderer): tools/check_gl_shader_parity.py
// fails if either text drifts. Do not edit one without the other; the parity of the rendered result depends on it.
#pragma once
namespace gfx { namespace gl {
static const char* const kUiVertexShader = R"(
uniform   vec2  uScreen;
attribute vec2  aPos;
attribute vec2  aUV;
attribute vec2  aLocalPos;
attribute vec2  aHalfSize;
attribute vec4  aColor;
attribute float aMode;
attribute float aRadius;

varying vec2  vUV;
varying vec2  vLocalPos;
varying vec2  vHalfSize;
varying vec4  vColor;
varying float vMode;
varying float vRadius;

void main(){
    vec2 ndc = (aPos / uScreen) * 2.0 - 1.0;
    ndc.y = -ndc.y;
    gl_Position = vec4(ndc, 0.0, 1.0);
    vUV       = aUV;
    vLocalPos = aLocalPos;
    vHalfSize = aHalfSize;
    vColor    = aColor;
    vMode     = aMode;
    vRadius   = aRadius;
}
)";
static const char* const kUiFragmentShader = R"(
#extension GL_OES_standard_derivatives : enable
precision highp float;

varying vec2  vUV;
varying vec2  vLocalPos;
varying vec2  vHalfSize;
varying vec4  vColor;
varying float vMode;
varying float vRadius;

uniform sampler2D uTex;

float roundedBoxSDF(vec2 lp, vec2 hs, float r){
    vec2 q = abs(lp) - hs + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main(){
    // Early discard — skip all work for fully transparent pixels
    if(vColor.a < 0.004) discard;

    int m = int(vMode + 0.5);

    if(m == 0){
        gl_FragColor = vColor;

    } else if(m == 1){
        // Text — sample alpha from font atlas
        float a = texture2D(uTex, vUV).a;
        if(a < 0.01) discard;
        gl_FragColor = vec4(vColor.rgb, vColor.a * a);

    } else if(m == 2){
        // Image — RGBA texture tinted by vertex color
        vec4 tex = texture2D(uTex, vUV);
        if(tex.a < 0.004) discard;
        gl_FragColor = tex * vColor;

    } else if(m == 3){
        // Rounded rect — SDF AA
        float r = max(vRadius, 0.5);
        float d = roundedBoxSDF(vLocalPos, vHalfSize, r);
        #ifdef GL_OES_standard_derivatives
            float aa = fwidth(d) * 0.75;
        #else
            float aa = 0.75;
        #endif
        float alpha = 1.0 - smoothstep(-aa, aa, d);
        if(alpha < 0.005) discard;
        gl_FragColor = vec4(vColor.rgb, vColor.a * alpha);

    } else if(m == 4){
        // Soft shadow — SDF measured from the ORIGINAL view edge.
        //   vHalfSize = original view half-size  (NOT the expanded quad).
        //   vRadius   = original corner radius   (NOT cornerRadius + blur).
        //   vUV.x     = blur spread in px, stored uniformly at every vertex.
        // d < 0 : inside view body  → full shadow (covered by view background)
        // d = 0 : exactly at edge   → full shadow
        // d = blur : one blur-radius outside → transparent
        float r    = max(vRadius, 0.0);
        float blur = max(vUV.x,   1.0);
        float d    = roundedBoxSDF(vLocalPos, vHalfSize, r);
        float alpha = 1.0 - smoothstep(0.0, blur, d);
        if(alpha < 0.004) discard;
        gl_FragColor = vec4(vColor.rgb, vColor.a * alpha);

    } else if(m == 5){
        // Outline (stroke) of a rounded rect: the band [-strokeW, 0] of the SDF.
        //   vUV.x = stroke width in px (stored uniformly at every vertex).
        float r  = max(vRadius, 0.5);
        float d  = roundedBoxSDF(vLocalPos, vHalfSize, r);
        #ifdef GL_OES_standard_derivatives
            float aa = fwidth(d) * 0.75;
        #else
            float aa = 0.75;
        #endif
        float w      = max(vUV.x, 0.5);
        float outerA = 1.0 - smoothstep(-aa, aa, d);
        float innerA = smoothstep(-w - aa, -w + aa, d);
        float alpha  = outerA * innerA;
        if(alpha < 0.005) discard;
        gl_FragColor = vec4(vColor.rgb, vColor.a * alpha);

    } else {
        gl_FragColor = vColor;
    }
}
)";
}}  // namespace gfx::gl
