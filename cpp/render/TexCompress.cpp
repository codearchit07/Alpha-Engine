// render/TexCompress.cpp - see TexCompress.h
#include "render/TexCompress.h"
#include <algorithm>
#include <cstring>
#include <thread>

namespace TexCompress {
namespace {

// ETC1 intensity modifiers: table t = { +a, +b, -a, -b }; the 2-bit pixel index (msb << 1 | lsb) picks one.
const int kMod[8][4] = {
    {2, 8, -2, -8},     {5, 17, -5, -17},   {9, 29, -9, -29},   {13, 42, -13, -42},
    {18, 60, -18, -60}, {24, 80, -24, -80}, {33, 106, -33, -106}, {47, 183, -47, -183}};

inline int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }
inline int expand4(int q) { return (q << 4) | q; }

struct SubBlock {
    int q[3];          // 4-bit base colour
    int table;         // 0..7
    int idx[8];        // 2-bit pixel index of each of its texels (in the order of `texel`)
    long err;          // squared error (in the mean-difference measure below)
};

// The best base colour + table + indices for the 8 texels `texel[0..7]` (each 3 channels, 0..255).
// The 4-4-4 base is the quantised mean. A modifier m moves all channels equally, so for a texel with per-channel differences d_c the squared error
// is 3 (m - mean(d_c))^2 + (a part that does not depend on m): only the MEAN difference decides which modifier is closest.
void encodeSub(const int (*texel)[3], SubBlock& out) {
    int sum[3] = {0, 0, 0};
    for (int i = 0; i < 8; i++) for (int c = 0; c < 3; c++) sum[c] += texel[i][c];
    int base[3];
    for (int c = 0; c < 3; c++) {
        const int mean = (sum[c] + 4) / 8;
        out.q[c] = std::min(15, (mean * 15 + 127) / 255);
        base[c] = expand4(out.q[c]);
    }
    int meanDiff[8];                                   // mean over the channels of (texel - base), x3 to stay in integers
    for (int i = 0; i < 8; i++) meanDiff[i] = (texel[i][0] - base[0]) + (texel[i][1] - base[1]) + (texel[i][2] - base[2]);
    long bestErr = -1;
    for (int t = 0; t < 8; t++) {
        long err = 0;
        int pick[8];
        for (int i = 0; i < 8; i++) {
            long e1 = -1;
            int bi = 0;
            for (int m = 0; m < 4; m++) {
                const long d = (long)meanDiff[i] - 3L * kMod[t][m];       // x3 scale: error ~ d^2
                const long e = d * d;
                if (e1 < 0 || e < e1) { e1 = e; bi = m; }
            }
            err += e1;
            pick[i] = bi;
        }
        if (bestErr < 0 || err < bestErr) {
            bestErr = err;
            out.table = t;
            for (int i = 0; i < 8; i++) out.idx[i] = pick[i];
        }
    }
    out.err = bestErr;
}

// One 4x4 block: rgb[16][3] with texel (x, y) at index x * 4 + y (the ETC column-major order).
void encodeBlock(const int (*rgb)[3], uint8_t* out) {
    SubBlock best[2];
    long bestErr = -1;
    int bestFlip = 0;
    for (int flip = 0; flip < 2; flip++) {
        int tex[2][8][3];
        int slot[2][8];
        int n[2] = {0, 0};
        for (int x = 0; x < 4; x++) {
            for (int y = 0; y < 4; y++) {
                const int sub = flip ? (y >= 2) : (x >= 2);
                const int t = x * 4 + y;
                for (int c = 0; c < 3; c++) tex[sub][n[sub]][c] = rgb[t][c];
                slot[sub][n[sub]] = t;
                n[sub]++;
            }
        }
        SubBlock s[2];
        encodeSub(tex[0], s[0]);
        encodeSub(tex[1], s[1]);
        const long err = s[0].err + s[1].err;
        if (bestErr < 0 || err < bestErr) {
            bestErr = err;
            bestFlip = flip;
            best[0] = s[0];
            best[1] = s[1];
            // remember which texel each index belongs to, through a second pass below
        }
    }
    // pixel indices: rebuild the texel -> sub-block mapping of the chosen flip
    uint16_t msb = 0, lsb = 0;
    int cnt[2] = {0, 0};
    for (int x = 0; x < 4; x++) {
        for (int y = 0; y < 4; y++) {
            const int sub = bestFlip ? (y >= 2) : (x >= 2);
            const int t = x * 4 + y;
            const int idx = best[sub].idx[cnt[sub]++];       // 0..3 = +a, +b, -a, -b
            if (idx & 2) msb |= (uint16_t)(1u << t);
            if (idx & 1) lsb |= (uint16_t)(1u << t);
        }
    }
    out[0] = (uint8_t)((best[0].q[0] << 4) | best[1].q[0]);
    out[1] = (uint8_t)((best[0].q[1] << 4) | best[1].q[1]);
    out[2] = (uint8_t)((best[0].q[2] << 4) | best[1].q[2]);
    out[3] = (uint8_t)((best[0].table << 5) | (best[1].table << 2) | bestFlip);    // diff bit (1) = 0: individual mode
    out[4] = (uint8_t)(msb >> 8);
    out[5] = (uint8_t)(msb & 0xFF);
    out[6] = (uint8_t)(lsb >> 8);
    out[7] = (uint8_t)(lsb & 0xFF);
}

// compresses the block rows [row0, row1) of one level
void compressRows(const uint8_t* rgba, int w, int h, int row0, int row1, uint8_t* out) {
    const int bw = (w + 3) / 4;
    for (int by = row0; by < row1; by++) {
        for (int bx = 0; bx < bw; bx++) {
            int rgb[16][3];
            for (int x = 0; x < 4; x++) {
                for (int y = 0; y < 4; y++) {
                    const int px = std::min(bx * 4 + x, w - 1), py = std::min(by * 4 + y, h - 1);    // edge texels repeat
                    const uint8_t* p = rgba + ((size_t)py * w + px) * 4;
                    const int t = x * 4 + y;
                    rgb[t][0] = p[0]; rgb[t][1] = p[1]; rgb[t][2] = p[2];
                }
            }
            encodeBlock(rgb, out + ((size_t)by * bw + bx) * 8);
        }
    }
}

// 2x2 box filter to half size (edges clamp)
void downsample(const std::vector<uint8_t>& src, int w, int h, std::vector<uint8_t>& dst, int nw, int nh) {
    dst.resize((size_t)nw * nh * 4);
    for (int y = 0; y < nh; y++) {
        for (int x = 0; x < nw; x++) {
            const int x0 = std::min(x * 2, w - 1), x1 = std::min(x * 2 + 1, w - 1);
            const int y0 = std::min(y * 2, h - 1), y1 = std::min(y * 2 + 1, h - 1);
            for (int c = 0; c < 4; c++) {
                const int s = src[((size_t)y0 * w + x0) * 4 + c] + src[((size_t)y0 * w + x1) * 4 + c] +
                              src[((size_t)y1 * w + x0) * 4 + c] + src[((size_t)y1 * w + x1) * 4 + c];
                dst[((size_t)y * nw + x) * 4 + c] = (uint8_t)((s + 2) / 4);
            }
        }
    }
}

}  // namespace

int levelCount(int w, int h) {
    int n = 1, m = std::max(w, h);
    while (m > 1) { m >>= 1; n++; }
    return n;
}

size_t levelBytes(int w, int h) { return (size_t)((w + 3) / 4) * (size_t)((h + 3) / 4) * 8; }

bool isOpaque(const uint8_t* rgba, int w, int h) {
    const size_t n = (size_t)w * h;
    for (size_t i = 0; i < n; i++) if (rgba[i * 4 + 3] != 255) return false;
    return true;
}

void compressMipChain(const uint8_t* rgba, int w, int h, std::vector<uint8_t>& out, int threads) {
    const int levels = levelCount(w, h);
    size_t total = 0;
    for (int l = 0; l < levels; l++) total += levelBytes(std::max(1, w >> l), std::max(1, h >> l));
    out.assign(total, 0);

    std::vector<uint8_t> cur(rgba, rgba + (size_t)w * h * 4), next;
    int cw = w, ch = h;
    size_t offset = 0;
    for (int l = 0; l < levels; l++) {
        const int bh = (ch + 3) / 4;
        const int nt = std::max(1, std::min(threads, bh / 16 + 1));
        if (nt == 1) {
            compressRows(cur.data(), cw, ch, 0, bh, out.data() + offset);
        } else {
            std::vector<std::thread> pool;
            for (int t = 0; t < nt; t++) {
                const int r0 = bh * t / nt, r1 = bh * (t + 1) / nt;
                pool.emplace_back([&, r0, r1] { compressRows(cur.data(), cw, ch, r0, r1, out.data() + offset); });
            }
            for (auto& th : pool) th.join();
        }
        offset += levelBytes(cw, ch);
        if (l + 1 < levels) {
            const int nw = std::max(1, cw >> 1), nh = std::max(1, ch >> 1);
            downsample(cur, cw, ch, next, nw, nh);
            cur.swap(next);
            cw = nw; ch = nh;
        }
    }
}

void decodeLevel(const uint8_t* blocks, int w, int h, std::vector<uint8_t>& rgba) {
    rgba.assign((size_t)w * h * 4, 255);
    const int bw = (w + 3) / 4, bh = (h + 3) / 4;
    for (int by = 0; by < bh; by++) {
        for (int bx = 0; bx < bw; bx++) {
            const uint8_t* b = blocks + ((size_t)by * bw + bx) * 8;
            const int flip = b[3] & 1;
            const int t1 = (b[3] >> 5) & 7, t2 = (b[3] >> 2) & 7;
            int base[2][3];
            for (int c = 0; c < 3; c++) {
                base[0][c] = expand4(b[c] >> 4);
                base[1][c] = expand4(b[c] & 15);
            }
            const int msb = (b[4] << 8) | b[5], lsb = (b[6] << 8) | b[7];
            for (int x = 0; x < 4; x++) {
                for (int y = 0; y < 4; y++) {
                    const int sub = flip ? (y >= 2) : (x >= 2);
                    const int t = x * 4 + y;
                    const int idx = (((msb >> t) & 1) << 1) | ((lsb >> t) & 1);
                    const int m = kMod[sub ? t2 : t1][idx];
                    const int px = bx * 4 + x, py = by * 4 + y;
                    if (px >= w || py >= h) continue;
                    uint8_t* p = rgba.data() + ((size_t)py * w + px) * 4;
                    for (int c = 0; c < 3; c++) p[c] = (uint8_t)clamp255(base[sub][c] + m);
                }
            }
        }
    }
}

}  // namespace TexCompress
