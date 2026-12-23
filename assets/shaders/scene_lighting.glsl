// Shared by every scene fragment program (resolved by ShaderSource_load): tone mapping and the two point lights.
// ACES filmic tonemapper
vec3 aces(vec3 x){
  float a=2.51,b=0.03,c=2.43,d=0.59,e=0.14;
  return clamp((x*(a*x+b))/(x*(c*x+d)+e),0.0,1.0);
}

uniform vec3  uPt0Pos;
uniform vec3  uPt0Color;
uniform float uPt0Intensity;
uniform float uPt0Radius;
uniform vec3  uPt1Pos;
uniform vec3  uPt1Color;
uniform float uPt1Intensity;
uniform float uPt1Radius;

// Point lights: skipped outright outside their radius (most pixels), diffuse only inside it.
vec3 pointLights(vec3 N,vec3 base,float metal){
  vec3 sum=vec3(0.0);
  if(uPt0Intensity>0.0){
    vec3 d0=uPt0Pos-vWorldPos;float q0=dot(d0,d0);
    if(q0<uPt0Radius*uPt0Radius){                                   // squared-distance test: no sqrt for the (many) pixels outside the light
      float a0=1.0-q0/(uPt0Radius*uPt0Radius);a0*=a0;
      sum+=uPt0Color*(a0*uPt0Intensity*max(dot(N,d0)*inversesqrt(max(q0,0.000001)),0.0))*base*(1.0-metal);
    }
  }
  if(uPt1Intensity>0.0){
    vec3 d1=uPt1Pos-vWorldPos;float q1=dot(d1,d1);
    if(q1<uPt1Radius*uPt1Radius){
      float a1=1.0-q1/(uPt1Radius*uPt1Radius);a1*=a1;
      sum+=uPt1Color*(a1*uPt1Intensity*max(dot(N,d1)*inversesqrt(max(q1,0.000001)),0.0))*base*(1.0-metal);
    }
  }
  return sum;
}
