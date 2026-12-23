precision mediump float;
varying vec3 vDir;
uniform sampler2D uTex;
uniform vec3  uSunDir;
uniform vec3  uSunColor;
uniform vec3  uFogColor;
uniform float uSkyHaze;
uniform float uSunSize;
uniform float uSunGlow;
// EXPERIMENT const: no trig, no fetch, no haze, no sun: what remains is geometry, depth test, fill and the pass itself.
void main(){
  vec3 sky=vec3(0.45,0.60,0.85);
  if(uSunSize>2.0) sky=texture2D(uTex,vec2(0.5,0.5)).rgb;   // never taken (uSunSize <= 1): keeps the uTex uniform alive for the backend
  gl_FragColor=vec4(sky,1.0);
}
