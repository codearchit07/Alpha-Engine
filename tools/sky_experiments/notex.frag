precision mediump float;
varying vec3 vDir;
uniform sampler2D uTex;
uniform vec3  uSunDir;      // world-space direction TOWARD the sun (not normalised)
uniform vec3  uSunColor;
uniform vec3  uFogColor;
uniform float uSkyHaze;     // 0..1: how far the horizon haze reaches into the sky
uniform float uSunSize;     // cos(angle) of the sun disc edge; >=0.99999 = no disc
uniform float uSunGlow;     // procedural halo around the sun; 0 = off
void main(){
  vec3 d=normalize(vDir);
  float u=atan(d.z,d.x)/(2.0*3.14159265)+0.5;
  float v=asin(clamp(d.y,-1.0,1.0))/3.14159265+0.5;
  vec3 sky=vec3(u,v,0.5);                    // EXPERIMENT notex: no texture fetch
  if(uSunSize>2.0) sky=texture2D(uTex,vec2(u,v)).rgb;   // never taken (uSunSize <= 1): keeps the uTex uniform alive for the backend

  // Horizon haze: the sky meets the distance fog instead of ending in a hard line.
  float h=clamp(1.0-abs(d.y)*2.5,0.0,1.0);
  sky=mix(sky,uFogColor,h*h*uSkyHaze);

  // Optional procedural sun (disabled by default: photo skyboxes usually have their own).
  if(uSunSize<0.99999||uSunGlow>0.0){
    vec3 L=normalize(uSunDir);
    float c=dot(d,L);
    vec3 sc=uSunColor/max(max(uSunColor.r,uSunColor.g),max(uSunColor.b,0.001));
    float disc=(uSunSize<0.99999)?smoothstep(uSunSize,uSunSize+(1.0-uSunSize)*0.35,c):0.0;
    float glow=(pow(max(c,0.0),96.0)*0.6+pow(max(c,0.0),10.0)*0.12)*uSunGlow;
    sky=mix(sky,sc,disc)+sc*glow;
  }
  gl_FragColor=vec4(sky,1.0);
}
