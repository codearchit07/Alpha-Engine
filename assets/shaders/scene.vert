// ── GPU skinning ──────────────────────────────────────────────────────────────
// Characters used to be skinned on the CPU every frame (per-vertex, ~4 ms each
// on the Tab) and re-uploaded. With uSkinned = 1 the same maths runs here:
// each bone matrix is uploaded as 3 rows (a 3x4 affine matrix), and every
// vertex blends up to 4 of them by aWeights — identical to Anim3D::applySkinning.
// GPU_BONE_VECS = MAX_BONES(72) * 3 rows. The engine rewrites this number to 3
// on devices whose vertex-uniform limit is too small (skinning then falls back
// to the CPU path automatically).
#define GPU_BONE_VECS 216
attribute vec3 aPos;
attribute vec3 aNorm;
attribute vec2 aUV;
attribute vec4 aJoints;    // bone indices (as floats)
attribute vec4 aWeights;   // bone weights
uniform vec4  uBones[GPU_BONE_VECS];
uniform float uSkinned;    // 0 = normal mesh, 1 = skin with uBones
// GPU instancing (vegetation, render/Foliage.cpp): with uInstanced = 1 each instance supplies position + uniform scale (aInstPos) and the
// sine / cosine of its yaw (aInstRot); uModel is then the identity and uMVP the view-projection. With 0 these attributes are not used.
attribute vec4 aInstPos;   // xyz = world position, w = uniform scale
attribute vec2 aInstRot;   // x = sin(yaw), y = cos(yaw)
uniform float uInstanced;  // 0 = normal draw, 1 = instanced draw
uniform vec2  uOutline;    // (0,0) = normal draw; else the outline shell: clip positions are pushed this far (NDC x, NDC y: the same number of pixels) away from the silhouette
uniform mat4 uMVP;
uniform mat4 uModel;
uniform mat4 uLightVP;
uniform vec3 uCamPos;   // world-space eye position (fog is measured from the camera)
varying vec2  vUV;

// (vDiff / vSpec - per-vertex diffuse and a pow() specular - were declared and computed here but the fragment shader never read them: removed.)

// BUG FIX (banded/blotchy ground+shadow rendering on some tablets, e.g.
// Samsung Galaxy Mali GPUs — present since the shader was first written,
// not a regression): these three varyings carry raw WORLD-SPACE values
// (position, its length, and a light-space projection of it), which can be
// tens to hundreds of units from the origin. The old declarations had no
// explicit precision, so they fell back to the fragment shader's blanket
// "precision mediump float" default. GLSL ES only guarantees mediump can
// represent roughly +/-2^14 with ~10 bits of *relative* precision — plenty
// for a 0..1 lighting value, but coarse for a 100-unit world position, and
// coarser still once it's fed through exp(-density * vFogDist) for fog
// blending, which amplifies small input steps into visible bands.
//
// Some GPU drivers (PowerVR, and many phones this shipped on) silently run
// "mediump" at full float precision regardless of the qualifier, which is
// why this was never seen during normal testing. Some Adreno and Mali
// drivers actually honour the reduced precision and will visibly band —
// this varies by driver version, not just vendor (see the vDiff/vSpec fix
// above, added after this same class of bug showed up on an Adreno tablet,
// the opposite of the Mali-only assumption this comment originally made).
// It shows up as striped, blotchy shading on ground/terrain (solid-colour
// uTint.a<0 mode) and can also cause shadow-map projection artifacts.
// Marking these three "highp" (must match between the vertex and fragment
// shader) fixes it on Mali without affecting drivers that already ran
// mediump at full precision.
varying highp float vFogDist;
varying highp vec3  vWorldPos;
varying vec3  vWorldNorm;
varying highp vec4  vLightSpacePos;

void main(){
  vUV = aUV;
  vec3 lp = aPos;
  vec3 ln = aNorm;
  if (uSkinned > 0.5) {
    vec4 p4 = vec4(aPos, 1.0);
    vec3 sp = vec3(0.0);
    vec3 sn = vec3(0.0);
    float tw = 0.0;
    for (int k = 0; k < 4; k++) {
      float w = aWeights[k];
      if (w > 0.00001) {
        int b = int(aJoints[k] + 0.5) * 3;
        vec4 r0 = uBones[b];
        vec4 r1 = uBones[b + 1];
        vec4 r2 = uBones[b + 2];
        sp += vec3(dot(r0, p4), dot(r1, p4), dot(r2, p4)) * w;
        sn += vec3(dot(r0.xyz, aNorm), dot(r1.xyz, aNorm), dot(r2.xyz, aNorm)) * w;
        tw += w;
      }
    }
    if (tw > 0.00001) { lp = sp; ln = normalize(sn); }   // else: bind pose, like the CPU path
  }
  if (uInstanced > 0.5) {
    lp = vec3(aInstRot.y * lp.x + aInstRot.x * lp.z, lp.y, -aInstRot.x * lp.x + aInstRot.y * lp.z) * aInstPos.w + aInstPos.xyz;
    ln = vec3(aInstRot.y * ln.x + aInstRot.x * ln.z, ln.y, -aInstRot.x * ln.x + aInstRot.y * ln.z);
  }
  vWorldPos  = vec3(uModel * vec4(lp, 1.0));
  mat3 N = mat3(uModel[0].xyz, uModel[1].xyz, uModel[2].xyz);
  vWorldNorm = normalize(N * ln);
  // FIX: fog distance used to be length(vWorldPos) = distance from the WORLD
  // ORIGIN, not from the camera, so fog thickness depended on where you stood
  // on the map (none near the origin, wrong everywhere else) and changing
  // fogDensity looked like it did nothing.
  vec4 clip = uMVP * vec4(lp, 1.0);
  vFogDist  = clip.w;                    // view depth (distance along the view axis): no per-vertex sqrt, and the same value in every scene program
  vLightSpacePos = uLightVP * vec4(vWorldPos, 1.0);
  gl_Position = clip;
  if (uOutline.y > 0.0) {
    // outline shell: a constant width ON SCREEN (a thin line at any distance): push the vertex along the screen-space direction of its normal
    vec4 pn = uMVP * vec4(lp + ln, 1.0);
    vec2 d = pn.xy / pn.w - gl_Position.xy / gl_Position.w;
    d = vec2(d.x * uOutline.y, d.y * uOutline.x);          // to pixel proportions (uOutline.x / uOutline.y = 1 / aspect)
    if (dot(d, d) > 1e-12) { gl_Position.xy += normalize(d) * uOutline * gl_Position.w; }
  }
}
