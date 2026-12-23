// Depth pre-pass: no colour. The same alpha test as scene.fs (threshold 0.01) so a cut-out texel (window glass, a fence) never writes depth.
precision mediump float;
varying vec2 vUV;
uniform sampler2D uTex;
uniform float uAlphaCut;
void main(){
  if (texture2D(uTex, vUV).a < uAlphaCut) discard;
  gl_FragColor = vec4(0.0);
}
