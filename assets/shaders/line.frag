precision mediump float;
uniform sampler2D uTex;
uniform float uUseTex;
varying vec2 vUV;
varying vec4 vColor;
void main(){
  vec4 c = vColor;
  if (uUseTex > 0.5) c *= texture2D(uTex, vUV);
  gl_FragColor = c;
}
