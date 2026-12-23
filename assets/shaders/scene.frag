precision mediump float;
// Full scene program: characters (GPU skinning, outline), weapons, the flat-colour ground quad and the fallback for every mesh. Cascaded shadows,
// PBR (GGX) specular, per-fragment fog. Baked static chunks and vegetation have their own lean programs (scene_static / scene_foliage).
varying vec2  vUV;
varying highp float vFogDist;
varying highp vec3  vWorldPos;
varying vec3  vWorldNorm;
varying highp vec4  vLightSpacePos;
uniform sampler2D uTex;
uniform vec4  uTint;
uniform vec3  uSunColor;
uniform vec3  uAmbient;
uniform float uExposure;
uniform float uInvGamma;         // 1 / display gamma
uniform vec3  uFogColor;
uniform float uFogDensity;
uniform float uShadowStrength;
uniform float uAlphaCut;            // alpha-test threshold for the current material
uniform float uAlphaOut;            // 1 = write the texture alpha (blended phase of the new graphics module); 0 / unset = opaque 1.0 as before
uniform float uShadowAmbient;       // ambient kept inside shadow (0..1)
// uSunDir / uCamPos are ALSO declared in scene.vert (highp there by default), so they must be highp here too or the program will not link.
uniform highp vec3 uSunL;            // unit vector toward the sun (CPU-normalised)
uniform highp vec3 uCamPos;
uniform float uHemiStrength;         // sky/ground ambient split
uniform vec3  uGroundTint;           // colour of light bounced up from the ground
uniform float uWrap;                 // half-Lambert wrap
uniform vec3  uTexLod;               // distance texture quality: x = start (m), y = 1 / length (1/m), z = most mip levels added (0 = off)
uniform vec3  uPBR;                  // surface defaults: x roughness, y metallic, z specular reflectance scale

#include "scene_shadow.glsl"
#include "scene_lighting.glsl"

// ── Physically based lighting: Cook-Torrance microfacet BRDF (GGX distribution, Smith visibility, Schlick Fresnel) ──────────────
// Radiometric note: the sun / point colours are scaled so that base * light * N.L is the finished diffuse (no 1/PI), i.e. light = radiance * PI;
// the specular lobe is therefore multiplied by PI to stay in the same units.
float D_GGX(float NdH,float a){
  float a2=a*a;
  float d=NdH*NdH*(a2-1.0)+1.0;
  return a2/(3.14159265*d*d+1e-4);
}
float V_SmithGGX(float NdV,float NdL,float a){        // Smith-Schlick-GGX visibility, already divided by 4 N.L N.V
  float k=a*0.5;
  float gv=NdV*(1.0-k)+k;
  float gl=NdL*(1.0-k)+k;
  return 0.25/(gv*gl+1e-4);
}
vec3 F_Schlick(vec3 f0,float VdH){
  float f=1.0-VdH;
  float f2=f*f;
  return f0+(vec3(1.0)-f0)*(f2*f2*f);
}
// One punctual light through the BRDF: returns (diffuse + specular) already multiplied by the light colour and N.L.
// `diffTerm` lets the sun use its wrapped N.L for the diffuse part (soft terminator) while the specular uses the real one.
vec3 pbrLight(vec3 N,vec3 V,vec3 Ldir,vec3 lightCol,vec3 base,vec3 f0,float metal,float rough,float diffTerm){
  if(uPBR.z<=0.001) return lightCol*(base*(1.0-metal)*diffTerm);    // pbrSpecular = 0: the lean path - diffuse only, no BRDF at all
  float NdL=max(dot(N,Ldir),0.0);
  if(NdL<=0.0) return lightCol*(base*(1.0-metal)*diffTerm);         // back-facing the light: nothing to reflect (only the wrapped diffuse)
  vec3 H=normalize(Ldir+V);
  float NdV=max(dot(N,V),0.001);
  float NdH=max(dot(N,H),0.0);
  float VdH=max(dot(V,H),0.0);
  float a=rough*rough;
  vec3 F=F_Schlick(f0,VdH);
  vec3 spec=F*(D_GGX(NdH,a)*V_SmithGGX(NdV,NdL,a)*NdL*3.14159265*uPBR.z);
  vec3 kD=(vec3(1.0)-F)*(1.0-metal);                  // energy conservation: what is reflected is not diffused; metals have no diffuse
  return lightCol*(base*kD*diffTerm+spec);
}

// Plain exponential distance fog
vec3 applyFog(vec3 col){
  float f=clamp(exp(-uFogDensity*vFogDist),0.0,1.0);
  return mix(uFogColor,col,f);
}

// LIGHTING (this runs for every pixel of the scene): physically based - a Cook-Torrance (GGX) BRDF for the sun (cascaded shadows) and the two
// point lights, hemispheric ambient (sky above, bounced ground below) for both the diffuse and the specular part, energy-conserving diffuse,
// then ACES tone mapping and gamma. Roughness / metallic / specular scale are the global defaults of engine_config.toml [Graphics] (a dielectric
// at roughness ~0.7 gives a soft sheen, not the oily look of the old Blinn-Phong); per-material maps need the glTF loader to carry them.
// Deliberately NOT here: colour grading, dithering, ground noise, fog glow.
void main(){
  vec3 N=vWorldNorm*(1.5-0.5*dot(vWorldNorm,vWorldNorm));   // one Newton step instead of normalize(): the vertex normals are unit, interpolation only shortens them a little
  vec3 L=uSunL;                                              // normalised once on the CPU
  float ndl=dot(N,L);
  float diff=clamp((ndl+uWrap)/(1.0+uWrap),0.0,1.0);          // wrap = 0 is plain Lambert; a little wrap softens the terminator

  // A face turned away from the sun is in its OWN shadow. It used to skip the shadow term (factor 1.0), so the wrapped-Lambert
  // light and the full ambient still reached it: a pale, bleached band on the dark side of every object, brighter than the
  // shadow it casts. Now the shadow-map result fades in over the first ~0.15 of N.L and back-facing sides are fully shadowed.
  float lit_=(ndl>0.0)?mix(0.0,shadow(vLightSpacePos,ndl),smoothstep(0.0,0.15,ndl)):0.0;
  float shadowFactor=mix(1.0,lit_,uShadowStrength);
  float ambientScale=mix(uShadowAmbient,1.0,shadowFactor);

  float hemi=N.y*0.5+0.5;                                      // surfaces facing up see the sky, facing down the ground
  vec3 ambient=mix(uAmbient,mix(uAmbient*uGroundTint*1.4,uAmbient*1.15,hemi),uHemiStrength)*ambientScale;

  if(uTint.a<0.0){
    vec3 g=uTint.rgb*(ambient+uSunColor*diff*shadowFactor);   // flat-colour surface (ground)
    gl_FragColor=vec4(applyFog(g),1.0);
    return;
  }

  // distance-based texture quality: the farther the surface is from the camera the coarser the mip level read (a LOD bias, free in the texture
  // unit): far texels are cheaper to fetch and cache far better. Only textures with a mip chain react (all glTF and cached 3D textures).
  float lodBias=clamp((vFogDist-uTexLod.x)*uTexLod.y,0.0,1.0)*uTexLod.z;
  vec4 c=texture2D(uTex,vUV,lodBias);
  if(c.a<uAlphaCut) discard;     // per-material alpha test (hair, lashes)
  vec3 srgb=clamp(mix(c.rgb,uTint.rgb,uTint.a),0.0,1.0);
  vec3 base=srgb*(srgb*(srgb*0.305306011+0.682171111)+0.012522878);   // sRGB -> linear, 3 MADs (max error ~0.5%) instead of 3 pow() = 6 SFU ops per pixel

  // ── PBR ──
  vec3 V=normalize(uCamPos-vWorldPos);
  float rough=clamp(uPBR.x,0.2,1.0);                    // (below ~0.2 a mediump GGX lobe runs out of precision)
  float metal=clamp(uPBR.y,0.0,1.0);
  vec3 f0=mix(vec3(0.04),base,metal);                   // dielectrics reflect 4%, metals tint their reflection by the base colour
  float NdV=max(dot(N,V),0.001);

  // sun: diffuse uses the wrapped N.L (soft terminator), specular the real one; both are shadowed
  vec3 lit=pbrLight(N,V,L,uSunColor*shadowFactor,base,f0,metal,rough,diff);

  // ambient: sky above / bounced ground below for the diffuse part, and the same two colours reflected for the specular part
  // (a cheap stand-in for an environment map), with the roughness-aware Fresnel so grazing angles pick up the sky
  if(uPBR.z>0.001){
    vec3 R=reflect(-V,N);
    vec3 skyCol=uAmbient*1.15;
    vec3 grdCol=uAmbient*uGroundTint*1.4;
    vec3 envSpec=mix(grdCol,skyCol,smoothstep(-0.25,0.6,R.y))*ambientScale;
    float ft=1.0-NdV;
    float ft2=ft*ft;
    vec3 Fa=f0+(max(vec3(1.0-rough),f0)-f0)*(ft2*ft2*ft);
    vec3 kDa=(vec3(1.0)-Fa)*(1.0-metal);
    lit+=base*kDa*ambient+envSpec*Fa*uPBR.z*(1.0-0.5*rough);
  }else{
    lit+=base*(1.0-metal)*ambient;                         // lean path: plain hemispheric ambient
  }


  lit+=pointLights(N,base,metal);                         // point lights: diffuse only, skipped outside their radius

  lit=aces(lit*uExposure);                               // filmic tone mapping (linear HDR in, display range out)
  lit=pow(lit,vec3(uInvGamma));                              // 1 / gamma comes from the CPU
  gl_FragColor=vec4(applyFog(lit),mix(1.0,c.a,uAlphaOut));   // opaque unless the draw is in the blended phase
}
