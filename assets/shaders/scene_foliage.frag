precision mediump float;
varying vec2  vUV;
varying highp float vFogDist;       // distance to the camera (texture LOD)
varying highp vec3  vWorldPos;
varying vec3  vWorldNorm;
varying highp vec4  vLightSpacePos;
varying highp vec3  vShadowMid;     // mid / far cascade coordinates, projected per vertex (scene_*.vert)
varying highp vec3  vShadowFar;
varying float vFog;                 // fog blend factor, computed per vertex (scene_*.vert)
varying vec3  vAmbient;             // hemispheric ambient, computed per vertex (before the shadow scaling)
uniform sampler2D uTex;
uniform vec4  uTint;
uniform vec3  uSunColor;
uniform float uExposure;
uniform float uInvGamma;         // 1 / display gamma
uniform vec3  uFogColor;
uniform float uShadowStrength;
uniform float uShadowAmbient;
uniform highp vec3 uSunL;            // unit vector toward the sun (CPU-normalised)
uniform float uWrap;
uniform vec3  uTexLod;
uniform float uAlphaCut;            // alpha-test threshold for the current material

#include "scene_shadow.glsl"
#include "scene_lighting.glsl"

// Matte lighting (a dielectric: wrapped-diffuse sun with cascaded shadows + hemispheric ambient + point lights), ACES, gamma, vertex fog.
vec3 shade(vec4 c){
  vec3 N=vWorldNorm*(1.5-0.5*dot(vWorldNorm,vWorldNorm));   // one Newton step instead of normalize(): the vertex normals are unit, interpolation only shortens them a little
  vec3 L=uSunL;                                              // normalised once on the CPU
  float ndl=dot(N,L);
  float diff=clamp((ndl+uWrap)/(1.0+uWrap),0.0,1.0);
  // faces turned away from the sun are in their own shadow; the map result fades in over the first ~0.15 of N.L
  float lit_=(ndl>0.0)?mix(0.0,shadowPre(vLightSpacePos,vShadowMid,vShadowFar),smoothstep(0.0,0.15,ndl)):0.0;
  float shadowFactor=mix(1.0,lit_,uShadowStrength);
  vec3 ambient=vAmbient*mix(uShadowAmbient,1.0,shadowFactor);
  vec3 srgb=clamp(mix(c.rgb,uTint.rgb,uTint.a),0.0,1.0);
  vec3 base=srgb*(srgb*(srgb*0.305306011+0.682171111)+0.012522878);   // sRGB -> linear, 3 MADs
  vec3 lit=uSunColor*shadowFactor*(base*diff)+base*ambient;
  lit+=pointLights(N,base,0.0);
  lit=aces(lit*uExposure);
  lit=pow(lit,vec3(uInvGamma));                              // 1 / gamma comes from the CPU
  return mix(uFogColor,lit,vFog);
}

// Alpha-tested vegetation: the texture is fetched and tested FIRST, so a discarded leaf pixel never runs the shadow lookups or the lighting.
void main(){
  float lodBias=clamp((vFogDist-uTexLod.x)*uTexLod.y,0.0,1.0)*uTexLod.z;
  vec4 c=texture2D(uTex,vUV,lodBias);
  if(c.a<uAlphaCut) discard;
  gl_FragColor=vec4(shade(c),1.0);
}
