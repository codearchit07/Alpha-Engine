precision mediump float;
varying vec3 vDir;
uniform sampler2D uTex;
uniform vec3  uSunDir;      // world-space direction TOWARD the sun (not normalised)
uniform vec3  uSunColor;
uniform vec3  uFogColor;
uniform float uSkyHaze;     // 0..1: how far the horizon haze reaches into the sky
uniform float uSunSize;     // cos(angle) of the sun disc edge; >=0.99999 = no disc
uniform float uSunGlow;     // procedural halo around the sun; 0 = off
// EXPERIMENT approx: polynomial atan2/asin instead of the library calls (same equirect mapping; errors are tiny against a 2.8 degree texel)
float atan2a(float y,float x){
  float ax=abs(x), ay=abs(y);
  float a=min(ax,ay)/max(max(ax,ay),0.0001);
  float s=a*a;
  float r=a*(0.9998660+s*(-0.3302995+s*(0.1801410+s*(-0.0851330+s*0.0208351))));
  if(ay>ax) r=1.57079633-r;
  if(x<0.0) r=3.14159265-r;
  return (y<0.0)?-r:r;
}
float asinA(float x){
  float ax=min(abs(x),1.0);
  float r=1.57079633-sqrt(1.0-ax)*(1.5707288+ax*(-0.2121144+ax*(0.0742610-0.0187293*ax)));
  return (x<0.0)?-r:r;
}
void main(){
  vec3 d=normalize(vDir);
  float u=atan2a(d.z,d.x)*(1.0/(2.0*3.14159265))+0.5;
  float v=asinA(clamp(d.y,-1.0,1.0))*(1.0/3.14159265)+0.5;
  vec3 sky=texture2D(uTex,vec2(u,v)).rgb;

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
