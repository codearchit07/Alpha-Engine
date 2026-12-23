// Shared by every scene fragment program (resolved by ShaderSource_load). Needs `vWorldPos` and the highp default for the depth maths.
// Cascaded shadow maps: near (crisp, around the player) -> mid -> far (coarse). See shadow() below.
uniform sampler2D uShadowMap;
uniform highp float uShadowBias;
uniform highp float uShadowTexel;       // 1 / near shadow map resolution
uniform sampler2D uShadowMap2;
uniform highp mat4 uLightVP2;           // world -> far light clip space
uniform float uFarShadowOn;             // 1 when the far map was rendered this frame
uniform highp vec3  uShadowCentre;      // centre of the near shadow map (world)
uniform highp float uShadowRange;       // its world radius = the max shadow distance
uniform highp float uFarTexel;
uniform highp float uFarBias;
uniform sampler2D uShadowMap3;
uniform highp mat4 uLightVP3;           // world -> mid light clip space
uniform float uMidShadowOn;
uniform highp float uMidTexel;
uniform highp float uMidBias;

// One depth comparison with BILINEAR weighting: the four texels around the sample
// point are each compared (lit / shadowed) and blended by the fractional
// position. This turns the hard stair-stepped texel grid into a smooth,
// still-sharp edge (about one texel wide) instead of jagged blocks.
float shadowBilinear(sampler2D map,highp vec2 uv,highp float depth,highp float texelSize){
  highp vec2 st=uv*(1.0/texelSize)-0.5;
  highp vec2 base=floor(st);
  highp vec2 f=st-base;
  highp vec2 uv0=(base+0.5)*texelSize;
  float s00=(texture2D(map,uv0).r>=depth)?1.0:0.0;
  float s10=(texture2D(map,uv0+vec2(texelSize,0.0)).r>=depth)?1.0:0.0;
  float s01=(texture2D(map,uv0+vec2(0.0,texelSize)).r>=depth)?1.0:0.0;
  float s11=(texture2D(map,uv0+vec2(texelSize,texelSize)).r>=depth)?1.0:0.0;
  return mix(mix(s00,s10,f.x),mix(s01,s11,f.x),f.y);
}

// PCF lookup against `map`. proj is already in [0,1]^3 and known in-bounds.
// uShadowPCFRadius (engine_config.toml shadow.pcfRadius / Debug panel "Shadow softness"):
//   ~0        -> one bilinear lookup: as sharp as the map allows, anti-aliased
//   > 0       -> two bilinear lookups offset by +-radius/2 texel along the
//                diagonals: a softer edge, radius = penumbra width in texels.
float pcf(sampler2D map,highp vec3 proj,highp float texelSize,highp float bias){
  return shadowBilinear(map,proj.xy,proj.z-bias,texelSize);   // ONE bilinear lookup (4 taps): no extra blur passes
}

// Projection of a world position into a cascade's [0,1]^3 texture space. The sun's shadow projection is orthographic (w = 1), so this is
// linear in the position: the lean scene programs (scene_static / scene_foliage) evaluate it per VERTEX and let the rasteriser interpolate it,
// instead of two 4x4 matrix products per pixel.
highp vec3 cascadeProj(highp mat4 vp,highp vec3 wpos){
  highp vec4 lp=vp*vec4(wpos,1.0);
  return lp.xyz/lp.w*0.5+0.5;
}

// One cascade looked up from an already projected position. Returns 1.0 = lit. `cover` = how far inside this map the point is:
// 0 outside / on the rim, rising to 1 at 10% of the map in, so neighbouring cascades cross-fade instead of meeting at a seam.
float cascadeSample(sampler2D map,highp vec3 pr,highp float texel,highp float bias,out float cover){
  float edge=min(min(pr.x,1.0-pr.x),min(pr.y,1.0-pr.y));
  if(edge<=0.0||pr.z<0.0||pr.z>1.0){cover=0.0;return 1.0;}
  cover=clamp(edge*10.0,0.0,1.0);
  // the mid / far maps are coarse and only seen at a distance: ONE depth compare (1 tap) instead of the near map's bilinear 4 taps
  return (texture2D(map,pr.xy).r>=pr.z-bias)?1.0:0.0;
}

// The near map: result sN and its weight wN (1 = the other maps are not needed). Without a mid / far map the near shadow fades out with
// distance instead of ending in a hard line.
float nearShadow(highp vec4 lsPos,out float wN){
  highp vec3 proj=lsPos.xyz/lsPos.w;
  proj=proj*0.5+0.5;
  float edge=min(min(proj.x,1.0-proj.x),min(proj.y,1.0-proj.y));   // >0 inside near map
  bool inNear=(edge>0.0&&proj.z>=0.0&&proj.z<=1.0);
  bool coarseOn=(uMidShadowOn>0.5||uFarShadowOn>0.5);
  float sN=1.0;
  wN=0.0;
  if(inNear){
    sN=pcf(uShadowMap,proj,uShadowTexel,uShadowBias);
    if(coarseOn){
      wN=clamp(edge/0.1,0.0,1.0);
    }else{
      wN=1.0;
      if(uShadowRange>1.0){
        highp vec2 dxz=vWorldPos.xz-uShadowCentre.xz;
        highp float r2=uShadowRange*uShadowRange;
        sN=mix(1.0,sN,1.0-smoothstep(0.5625*r2,r2,dot(dxz,dxz)));            // squared distance (no sqrt): full strength to 75% of the max distance, gone at 100%
      }
    }
  }
  return sN;
}

// Cross-fades the near result into the mid and far cascades (the farthest fades to "lit" at its rim, so a shadow never ends in a hard line).
float blendCascades(float sN,float wN,highp vec3 prMid,highp vec3 prFar){
  float sM=1.0;
  float wM=0.0;
  if(uMidShadowOn>0.5) sM=cascadeSample(uShadowMap3,prMid,uMidTexel,uMidBias,wM);
  float sF=1.0;
  if(uFarShadowOn>0.5){
    float wF=0.0;
    sF=cascadeSample(uShadowMap2,prFar,uFarTexel,uFarBias,wF);
    sF=mix(1.0,sF,wF);
  }
  float coarse=mix(sF,sM,wM);
  return mix(coarse,sN,wN);
}

// Cascaded shadow map: near (sharpest, around the player) -> mid -> far (coarsest, widest). Each level is used where it covers and
// cross-faded into the next one over the outer 10% of its map.
// shadow():    projects the mid / far positions per pixel (scene.frag).
// shadowPre(): takes them from the vertex shader's interpolated varyings (scene_static / scene_foliage).
float shadow(highp vec4 lsPos,float NdotL){
  float wN;
  float sN=nearShadow(lsPos,wN);
  if(wN>=1.0) return sN;     // well inside the near map: the other maps are not even sampled
  highp vec3 prMid=(uMidShadowOn>0.5)?cascadeProj(uLightVP3,vWorldPos):vec3(0.0);
  highp vec3 prFar=(uFarShadowOn>0.5)?cascadeProj(uLightVP2,vWorldPos):vec3(0.0);
  return blendCascades(sN,wN,prMid,prFar);
}
float shadowPre(highp vec4 lsPos,highp vec3 prMid,highp vec3 prFar){
  float wN;
  float sN=nearShadow(lsPos,wN);
  if(wN>=1.0) return sN;
  return blendCascades(sN,wN,prMid,prFar);
}
