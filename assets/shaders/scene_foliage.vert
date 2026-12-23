// scene_foliage: lean vertex program (no skinning, vertices already in world space: no model matrix).
attribute vec3 aPos;
attribute vec3 aNorm;
attribute vec2 aUV;
// GPU instancing (vegetation, render/Foliage.cpp): with uInstanced = 1 each instance supplies position + uniform scale (aInstPos) and the
// sine / cosine of its yaw (aInstRot); uModel is then the identity and uMVP the view-projection. With 0 these attributes are not used.
attribute vec4 aInstPos;   // xyz = world position, w = uniform scale
attribute vec2 aInstRot;   // x = sin(yaw), y = cos(yaw)
uniform float uInstanced;  // 0 = normal draw, 1 = instanced draw
uniform mat4 uMVP;
uniform mat4 uLightVP;
uniform highp mat4 uLightVP2;
uniform highp mat4 uLightVP3;
uniform vec3 uCamPos;   // world-space eye position (fog is measured from the camera)
uniform float uFogDensity;
uniform vec3  uAmbient;
uniform float uHemiStrength;
uniform vec3  uGroundTint;
varying vec2  vUV;

// (vDiff / vSpec - per-vertex diffuse and a pow() specular - were declared and computed here but the fragment shader never read them: removed.)

// highp varyings: raw world-space values band on Mali/Adreno drivers that really honour mediump (declarations must match the fragment shader).
varying highp float vFogDist;
varying highp vec3  vWorldPos;
varying vec3  vWorldNorm;
varying highp vec4  vLightSpacePos;
varying highp vec3  vShadowMid;    // mid / far shadow-cascade coordinates in [0,1]^3 (the sun projection is orthographic: linear, so exact when interpolated)
varying highp vec3  vShadowFar;
varying float vFog;        // exp(-fogDensity * distance), per vertex: baked chunks / vegetation are finely tessellated, so the interpolation is exact enough
varying vec3  vAmbient;    // sky / bounced-ground ambient by the vertex normal (the fragment shader only scales it by the shadow)

void main(){
  vUV = aUV;
  vec3 lp = aPos;
  vec3 ln = aNorm;
  if (uInstanced > 0.5) {
    lp = vec3(aInstRot.y * lp.x + aInstRot.x * lp.z, lp.y, -aInstRot.x * lp.x + aInstRot.y * lp.z) * aInstPos.w + aInstPos.xyz;
    ln = vec3(aInstRot.y * ln.x + aInstRot.x * ln.z, ln.y, -aInstRot.x * ln.x + aInstRot.y * ln.z);
  }
  vWorldPos  = lp;
  vWorldNorm = ln;                                       // unit length already (baked normals / a rotation of them): the fragment shader normalises
  // FIX: fog distance used to be length(vWorldPos) = distance from the WORLD
  // ORIGIN, not from the camera, so fog thickness depended on where you stood
  // on the map (none near the origin, wrong everywhere else) and changing
  // fogDensity looked like it did nothing.
  vec4 clip = uMVP * vec4(lp, 1.0);
  float fogDist = clip.w;                // view depth: no per-vertex sqrt (identical in scene.vert, so fog never differs between programs)
  vFogDist  = fogDist;
  vFog = clamp(exp(-uFogDensity * fogDist), 0.0, 1.0);
  float hemi = ln.y * 0.5 + 0.5;
  vAmbient = mix(uAmbient, mix(uAmbient * uGroundTint * 1.4, uAmbient * 1.15, hemi), uHemiStrength);
  vLightSpacePos = uLightVP * vec4(lp, 1.0);
  vShadowMid = (uLightVP3 * vec4(lp, 1.0)).xyz * 0.5 + 0.5;
  vShadowFar = (uLightVP2 * vec4(lp, 1.0)).xyz * 0.5 + 0.5;
  gl_Position = clip;
}
