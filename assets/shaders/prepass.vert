// Depth pre-pass of the static chunks (DrawCalls.cpp API_drawStaticBatches): position + UV only; the fragment shader only alpha-tests.
attribute vec3 aPos;
attribute vec2 aUV;
uniform mat4 uMVP;
varying vec2 vUV;
void main(){
  vUV = aUV;
  gl_Position = uMVP * vec4(aPos, 1.0);
}
