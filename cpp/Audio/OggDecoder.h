#pragma once
// =============================================================================
// Audio/OggDecoder.h — .ogg (Vorbis) decoding via Android's system media codec
// =============================================================================
// This engine builds without the NDK and never links NDK/Termux stub libraries
// at build time (see /topics/technical-patterns.md) — every system library is
// resolved with dlopen/dlsym at runtime instead. Rather than vendor a Vorbis
// decoder, .ogg files are decoded with Android's OWN system decoder
// (libmediandk.so's NdkMedia C API: AMediaExtractor + AMediaCodec), which every
// Android device already ships and which supports Vorbis. The handful of
// function pointers and struct layouts this needs are declared locally in
// OggDecoder.cpp (mirroring the public, ABI-stable NdkMedia headers) instead of
// requiring NDK headers to be present at build time.
//
// UNTESTED ON DEVICE — no way to run it in this environment. If a device logs
// "Ogg: ..." errors, that is the first thing to check.
// =============================================================================
#include <cstdint>
#include <cstddef>

namespace OggDecoder {

// Call once, before the first ogg_decode() — a writable directory for the one
// small temp file AMediaExtractor needs (it reads from a file descriptor, not
// a memory buffer). Typically "<app base path>/cache/AudioTmp".
void setTempDir(const char* dir);

// Decodes a whole .ogg file already in memory (e.g. read from an AAsset) into
// 16-bit PCM, interleaved, matching decodeWav()'s output contract exactly so it
// plugs into the same playback path. Returns nullptr on failure (logs why);
// the caller frees the returned buffer with free().
uint8_t* decode(const uint8_t* data, size_t size,
                int* outChannels, int* outSampleRate, uint32_t* outBytes);

// True once libmediandk.so and every symbol this needs were found. If false,
// decode() always fails (and says so once, not on every call).
bool available();

} // namespace OggDecoder
