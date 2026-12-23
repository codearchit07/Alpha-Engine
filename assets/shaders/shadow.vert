// Depth-only pass. Supports GPU skinning so animated characters cast the
// shadow of the pose they are actually in (see scene.vs for the layout).
#define GPU_BONE_VECS 216
attribute vec3 aPos;
attribute vec4 aJoints;
attribute vec4 aWeights;
uniform mat4  uMVP;
uniform vec4  uBones[GPU_BONE_VECS];
uniform float uSkinned;
void main(){
  vec3 lp = aPos;
  if (uSkinned > 0.5) {
    vec4 p4 = vec4(aPos, 1.0);
    vec3 sp = vec3(0.0);
    float tw = 0.0;
    for (int k = 0; k < 4; k++) {
      float w = aWeights[k];
      if (w > 0.00001) {
        int b = int(aJoints[k] + 0.5) * 3;
        sp += vec3(dot(uBones[b], p4), dot(uBones[b + 1], p4), dot(uBones[b + 2], p4)) * w;
        tw += w;
      }
    }
    if (tw > 0.00001) lp = sp;
  }
  gl_Position = uMVP * vec4(lp, 1.0);
}
