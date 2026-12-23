attribute vec3 aPos;
uniform mat4 uVP;
varying vec3 vDir;
void main(){
  vDir=aPos;
  vec4 p=uVP*vec4(aPos,1.0);
  gl_Position=p.xyww;
}
