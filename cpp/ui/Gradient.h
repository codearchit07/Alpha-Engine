#pragma once
#include "../core/Color.h"
#include <vector>
#include <cmath>
#include <algorithm>

// ── GradientStop ──────────────────────────────────────────────────────────────
struct GradientStop {
    Color color;
    float position = 0.f;  // 0.0 (start) → 1.0 (end)
};

// ── Gradient ──────────────────────────────────────────────────────────────────
// Supports Linear (any angle), Radial, and Angular gradients with unlimited
// color stops.
//
// Rendering strategy:
//   Linear → CPU computes 4 corner colors → Batch quad with per-vertex color
//   Radial → Batch::radialGradientQuad (triangle fan from center, no shader)
//   Angular → approximated as N thin quads around center
//
// Usage:
//   view->setGradient(Gradient::Linear(Color::RED, Color::BLUE));
//   view->setGradient(Gradient::Radial(Color::WHITE, Color::hex(0x001133)));
//   view->setGradient(Gradient::LinearAngle(45.f, {stops...}));
// ─────────────────────────────────────────────────────────────────────────────

struct Gradient {
    enum class Type {
        NONE,
        LINEAR_H,       // left  → right
        LINEAR_V,       // top   → bottom
        LINEAR_DIAG_TL, // top-left  → bottom-right
        LINEAR_DIAG_TR, // top-right → bottom-left
        LINEAR_ANGLE,   // arbitrary angle in degrees (0=right, 90=down)
        RADIAL,         // center → edge  (uses triangle fan)
        ANGULAR,        // rotates around center  (approximated)
    };

    Type                     type  = Type::NONE;
    float                    angle = 0.f;   // degrees, for LINEAR_ANGLE / ANGULAR
    std::vector<GradientStop> stops;

    bool valid() const { return type != Type::NONE && stops.size() >= 2; }

    // ── Factories ─────────────────────────────────────────────────

    static Gradient Linear(Color from, Color to) {
        return { Type::LINEAR_H, 0, {{from,0.f},{to,1.f}} };
    }
    static Gradient LinearV(Color top, Color bot) {
        return { Type::LINEAR_V, 0, {{top,0.f},{bot,1.f}} };
    }
    static Gradient LinearAngle(float deg, Color from, Color to) {
        return { Type::LINEAR_ANGLE, deg, {{from,0.f},{to,1.f}} };
    }
    static Gradient LinearAngle(float deg, std::vector<GradientStop> s) {
        return { Type::LINEAR_ANGLE, deg, std::move(s) };
    }
    static Gradient Radial(Color center, Color edge) {
        return { Type::RADIAL, 0, {{center,0.f},{edge,1.f}} };
    }
    static Gradient Radial(std::vector<GradientStop> s) {
        return { Type::RADIAL, 0, std::move(s) };
    }
    static Gradient Angular(float startDeg, Color from, Color to) {
        return { Type::ANGULAR, startDeg, {{from,0.f},{to,1.f}} };
    }
    static Gradient Diagonal(Color topLeft, Color bottomRight) {
        return { Type::LINEAR_DIAG_TL, 0, {{topLeft,0.f},{bottomRight,1.f}} };
    }
    // Multi-stop helpers
    static Gradient MultiStop(Type t, std::vector<GradientStop> s, float deg=0) {
        return { t, deg, std::move(s) };
    }

    // ── Sampling ──────────────────────────────────────────────────
    // Sample the gradient at position t ∈ [0,1]
    Color sample(float t) const {
        if(stops.empty()) return Color::TRANSPARENT;
        if(stops.size() == 1) return stops[0].color;
        t = std::max(0.f, std::min(1.f, t));
        for(int i = 0; i < (int)stops.size()-1; i++) {
            const GradientStop& a = stops[i];
            const GradientStop& b = stops[i+1];
            if(t <= b.position) {
                float range = b.position - a.position;
                float local = (range > 1e-5f) ? (t - a.position) / range : 1.f;
                return a.color.lerp(b.color, local);
            }
        }
        return stops.back().color;
    }

    // ── Corner color computation for Batch quad ────────────────────
    // For linear gradients, compute the 4 quad corner colors.
    // Returns false if gradient type needs special rendering (e.g. RADIAL).
    bool cornerColors(Color& tl, Color& tr, Color& bl, Color& br) const {
        switch(type) {
            case Type::LINEAR_H:
                tl = bl = sample(0.f);
                tr = br = sample(1.f);
                return true;

            case Type::LINEAR_V:
                tl = tr = sample(0.f);
                bl = br = sample(1.f);
                return true;

            case Type::LINEAR_DIAG_TL:
                tl       = sample(0.f);
                tr = bl  = sample(0.5f);
                br       = sample(1.f);
                return true;

            case Type::LINEAR_DIAG_TR:
                tr       = sample(0.f);
                tl = br  = sample(0.5f);
                bl       = sample(1.f);
                return true;

            case Type::LINEAR_ANGLE: {
                // Project each corner onto the gradient axis
                float rad = angle * 3.14159265f / 180.f;
                float dx  = cosf(rad), dy = sinf(rad);
                // Normalized corner positions: ±0.5 on both axes
                auto proj = [&](float nx, float ny) -> float {
                    return std::max(0.f, std::min(1.f,
                           (nx * dx + ny * dy) * 0.5f + 0.5f));
                };
                tl = sample(proj(-0.5f, -0.5f));
                tr = sample(proj( 0.5f, -0.5f));
                bl = sample(proj(-0.5f,  0.5f));
                br = sample(proj( 0.5f,  0.5f));
                return true;
            }

            case Type::RADIAL:
            case Type::ANGULAR:
                // These need special rendering (triangle fan / segment fan)
                return false;

            default:
                tl = tr = bl = br = Color::TRANSPARENT;
                return true;
        }
    }
};
