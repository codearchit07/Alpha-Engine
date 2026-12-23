attribute vec3 aPos;
attribute vec2 aUV;
attribute vec4 aColor;
uniform mat4 uVP;
varying vec2 vUV;
varying vec4 vColor;
void main(){
  vUV = aUV;
  vColor = aColor;
  gl_Position = uVP * vec4(aPos, 1.0);
}
