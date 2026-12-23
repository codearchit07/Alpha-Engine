#pragma once
#include <cmath>

struct Color {
    float r, g, b, a;

    Color(float r=1,float g=1,float b=1,float a=1): r(r),g(g),b(b),a(a){}

    // From 0xRRGGBB
    static Color hex(unsigned int h, float alpha=1.0f) {
        return Color(((h>>16)&0xFF)/255.f, ((h>>8)&0xFF)/255.f, (h&0xFF)/255.f, alpha);
    }
    // From 0xRRGGBBAA
    static Color rgba(unsigned int h) {
        return Color(((h>>24)&0xFF)/255.f,((h>>16)&0xFF)/255.f,((h>>8)&0xFF)/255.f,(h&0xFF)/255.f);
    }

    Color withAlpha(float na) const { return Color(r,g,b,na); }

    Color lerp(const Color& o, float t) const {
        return Color(r+(o.r-r)*t, g+(o.g-g)*t, b+(o.b-b)*t, a+(o.a-a)*t);
    }

    Color operator*(float s) const { return Color(r*s,g*s,b*s,a*s); }

    // Premultiply for blending
    Color premul() const { return Color(r*a,g*a,b*a,a); }

    static const Color WHITE;
    static const Color BLACK;
    static const Color TRANSPARENT;
    static const Color RED;
    static const Color GREEN;
    static const Color BLUE;
};

inline const Color Color::WHITE       = Color(1,1,1,1);
inline const Color Color::BLACK       = Color(0,0,0,1);
inline const Color Color::TRANSPARENT = Color(0,0,0,0);
inline const Color Color::RED         = Color(1,0,0,1);
inline const Color Color::GREEN       = Color(0,1,0,1);
inline const Color Color::BLUE        = Color(0,0,1,1);
