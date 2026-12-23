// render/TexCompress.h - CPU texture compression for opaque model textures: ETC2 RGB8 (GL_COMPRESSED_RGB8_ETC2, 4 bits per pixel, core in OpenGL ES 3.0).
//
// 1/8 of the memory traffic of RGBA8 for every texel a pixel shader samples - the cost the profiler's "touched MB" line counts. The blocks are
// written in the ETC1 "individual" mode (valid ETC2 too): two 2x4 / 4x2 sub-blocks, each a 4-4-4 base colour and one of 8 intensity tables.
// The encoder is meant to run ONCE per texture: the result is cached on disk (see loaders/GltfLoader.h _uploadCompressed).
#pragma once
#include <cstdint>
#include <vector>

namespace TexCompress {

constexpr unsigned kGlCompressedRgb8Etc2 = 0x9274;   // GL_COMPRESSED_RGB8_ETC2

// Number of mip levels of a w x h image, down to 1 x 1.
int  levelCount(int w, int h);
// Bytes of one compressed level of size w x h (4x4 blocks, 8 bytes each; edges rounded up).
size_t levelBytes(int w, int h);

// True when every pixel of an RGBA8 image is opaque (alpha 255): only those are compressed (ETC2 RGB8 has no alpha).
bool isOpaque(const uint8_t* rgba, int w, int h);

// Compresses an opaque RGBA8 image and ALL its mip levels (2x2 box filter) into one buffer, level 0 first, levels back to back.
// Level l has size max(1, w >> l) x max(1, h >> l) and takes levelBytes() bytes. Uses up to `threads` threads.
void compressMipChain(const uint8_t* rgba, int w, int h, std::vector<uint8_t>& out, int threads = 4);

// The reverse, for tests: decodes one compressed level to RGBA8 (alpha 255).
void decodeLevel(const uint8_t* blocks, int w, int h, std::vector<uint8_t>& rgba);

}  // namespace TexCompress
