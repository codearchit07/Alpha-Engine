#include <math.h>
#include <string.h>
#include "math/MatrixMath.h"

// Note: These functions use constant arguments where possible for optimization
void matIdentity(float* m) {
    memset(m, 0, 64);
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

void matMul(float* o, const float* a, const float* b) {
    float r[16];
    for(int c=0; c<4; c++)
        for(int r0=0; r0<4; r0++)
            r[c*4+r0] = a[r0]*b[c*4] + a[4+r0]*b[c*4+1] + a[8+r0]*b[c*4+2] + a[12+r0]*b[c*4+3];
    memcpy(o, r, 64);
}

void matPerspective(float* m, float fov, float asp, float n, float f) {
    float s = 1.0f / tanf(fov * 0.5f);
    memset(m, 0, 64);
    m[0] = s / asp; 
    m[5] = s;
    m[10] = (f + n) / (n - f);
    m[11] = -1.0f;
    m[14] = (2.0f * f * n) / (n - f);
}

void matTranslate(float* m, float x, float y, float z) {
    matIdentity(m);
    m[12] = x; m[13] = y; m[14] = z;
}

void matRotateX(float* m, float a) {
    matIdentity(m);
    m[5] = cosf(a);  m[6] = sinf(a);
    m[9] = -sinf(a); m[10] = cosf(a);
}

void matRotateY(float* m, float a) {
    matIdentity(m);
    m[0] = cosf(a);  m[2] = -sinf(a);
    m[8] = sinf(a);  m[10] = cosf(a);
}

void matRotateZ(float* m, float a) {
    matIdentity(m);
    m[0] = cosf(a);  m[1] = sinf(a);
    m[4] = -sinf(a); m[5] = cosf(a);
}

void matRotateYX(float* m, float yaw, float pitch)
{
    float RY[16], RX[16];
    matRotateY(RY, yaw);
    matRotateX(RX, pitch);
    matMul(m, RY, RX);
}

void matLookAt(float* V, float ex, float ey, float ez,
                          float tx, float ty, float tz)
{
    // Forward = normalize(target - eye)
    float fx = tx-ex, fy = ty-ey, fz = tz-ez;
    float len = sqrtf(fx*fx + fy*fy + fz*fz);
    if(len < 1e-5f) { matIdentity(V); return; }
    fx/=len; fy/=len; fz/=len;

    // Right = Forward × WorldUp(0,1,0)  →  (-fz, 0, fx)
    float rx = -fz, ry = 0.0f, rz = fx;
    len = sqrtf(rx*rx + rz*rz);
    if(len < 1e-5f) { matIdentity(V); return; } // looking straight up/down
    rx/=len; rz/=len;

    // Up = Right × Forward
    float ux = ry*fz - rz*fy;
    float uy = rz*fx - rx*fz;
    float uz = rx*fy - ry*fx;

    // Column-major view matrix:
    // [ rx  ux  -fx   -dot(r,eye) ]
    // [ ry  uy  -fy   -dot(u,eye) ]
    // [ rz  uz  -fz    dot(f,eye) ]
    // [  0   0    0   1           ]
    V[0]=rx;  V[1]=ux;  V[2]=-fx;  V[3]=0.0f;
    V[4]=ry;  V[5]=uy;  V[6]=-fy;  V[7]=0.0f;
    V[8]=rz;  V[9]=uz;  V[10]=-fz; V[11]=0.0f;
    V[12]=-(rx*ex + ry*ey + rz*ez);
    V[13]=-(ux*ex + uy*ey + uz*ez);
    V[14]= (fx*ex + fy*ey + fz*ez);
    V[15]=1.0f;
}

// ── matOrtho — symmetric orthographic projection (column-major, GL convention)
void matOrtho(float* m, float l, float r, float b, float t, float n, float f) {
    for(int i=0;i<16;i++) m[i]=0.f;
    m[0]  =  2.f/(r-l);
    m[5]  =  2.f/(t-b);
    m[10] = -2.f/(f-n);
    m[12] = -(r+l)/(r-l);
    m[13] = -(t+b)/(t-b);
    m[14] = -(f+n)/(f-n);
    m[15] =  1.f;
}

// ── matModel — Y-rotation + translation model matrix (column-major)
#include <math.h>
void matModel(float* m, float x, float y, float z, float ry) {
    float c = cosf(ry), s = sinf(ry);
    m[0]= c;  m[1]=0.f; m[2]=-s;  m[3]=0.f;
    m[4]=0.f; m[5]=1.f; m[6]=0.f; m[7]=0.f;
    m[8]= s;  m[9]=0.f; m[10]= c; m[11]=0.f;
    m[12]=x;  m[13]=y;  m[14]=z;  m[15]=1.f;
}

void matScale3(float* m,float x,float y,float z){
    matIdentity(m);m[0]=x;m[5]=y;m[10]=z;
}
