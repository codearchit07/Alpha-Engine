#pragma once
#include "core/FontRenderer.h"
#include "../core/Dp.h"
#include <map>
#include <memory>
#include <vector>
#include <cmath>

class FontCache {
public:
    static FontCache& get() { static FontCache inst; return inst; }

    void loadData(unsigned char* data, size_t size) {
        fontData.assign(data, data+size);
    }

    Font* getFont(int pixelSize) {
        auto it = cache.find(pixelSize);
        if(it != cache.end()) return it->second.get();
        if(fontData.empty()) return nullptr;
        auto f = std::make_unique<Font>();
        if(!f->loadFromMemory(fontData.data(), fontData.size(), pixelSize)) return nullptr;
        Font* ptr = f.get();
        cache[pixelSize] = std::move(f);
        return ptr;
    }

    Font* sp(float spSize) {
        int px = (int)std::round(DP::sp(spSize));
        if(px<6)  px=6;
        if(px>256) px=256;
        return getFont(px);
    }

    // ── Called after GL context loss (onSurfaceCreated) ──────────
    // Re-uploads all cached atlas textures without re-rasterising.
    void reloadAllTextures() {
        for(auto& kv : cache)
            if(kv.second) kv.second->reloadTexture();
    }

    void clear() { cache.clear(); }

    // Sizes are in Alpha Units (AU) — see core/Dp.h.
    Font* tiny()   { return sp(20); }
    Font* small()  { return sp(24); }
    Font* body()   { return sp(28); }
    Font* medium() { return sp(32); }
    Font* large()  { return sp(40); }
    Font* title()  { return sp(48); }
    Font* hero()   { return sp(64); }
    Font* atSp(int s){ return sp((float)s); }  // alias used by AssetManager

private:
    std::map<int, std::unique_ptr<Font>> cache;
    std::vector<unsigned char>           fontData;
};

#define FONTS FontCache::get()
