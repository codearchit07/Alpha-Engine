// =============================================================================
// Audio/OggDecoder.cpp
// =============================================================================
// See OggDecoder.h. All NdkMedia types/functions below are declared locally —
// matching the public, long-stable (since API 21) NdkMedia C headers — and
// resolved from libmediandk.so with dlopen/dlsym, per this project's rule of
// never linking NDK/system stub libraries at build time.
//
// UNTESTED ON DEVICE. The function signatures and AMediaCodecBufferInfo layout
// are written from the documented, stable public NdkMedia ABI, but nothing
// here could be run against a real libmediandk.so in this environment — the
// dlsym lookups either resolve correctly on device or every one of them is
// logged by name so a mismatch is diagnosable from logcat.
// =============================================================================
#define TAG "Ogg"
#include "OggDecoder.h"
#include "foundation/Log.h"
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace OggDecoder {
namespace {

// ── Minimal NdkMedia declarations (opaque handles + the handful of functions
//    and the one struct this file needs) ───────────────────────────────────
extern "C" {
struct AMediaExtractor; struct AMediaCodec; struct AMediaFormat;
typedef int media_status_t;
struct AMediaCodecBufferInfo { int32_t offset; int32_t size; int64_t presentationTimeUs; uint32_t flags; };
}

// Function pointer types (dlsym targets)
using Fn_Extractor_new              = AMediaExtractor* (*)();
using Fn_Extractor_delete           = media_status_t   (*)(AMediaExtractor*);
using Fn_Extractor_setDataSourceFd  = media_status_t   (*)(AMediaExtractor*, int, int64_t, int64_t);
using Fn_Extractor_getTrackCount    = size_t           (*)(AMediaExtractor*);
using Fn_Extractor_getTrackFormat   = AMediaFormat*    (*)(AMediaExtractor*, size_t);
using Fn_Extractor_selectTrack      = media_status_t   (*)(AMediaExtractor*, size_t);
using Fn_Extractor_readSampleData   = ssize_t          (*)(AMediaExtractor*, uint8_t*, size_t);
using Fn_Extractor_advance          = bool             (*)(AMediaExtractor*);
using Fn_Extractor_getSampleTime    = int64_t          (*)(AMediaExtractor*);

using Fn_Format_delete              = media_status_t   (*)(AMediaFormat*);
using Fn_Format_getInt32            = bool             (*)(AMediaFormat*, const char*, int32_t*);
using Fn_Format_getString           = bool             (*)(AMediaFormat*, const char*, const char**);

using Fn_Codec_createDecoderByType  = AMediaCodec*     (*)(const char*);
using Fn_Codec_configure            = media_status_t   (*)(AMediaCodec*, const AMediaFormat*, void*, void*, uint32_t);
using Fn_Codec_start                = media_status_t   (*)(AMediaCodec*);
using Fn_Codec_stop                 = media_status_t   (*)(AMediaCodec*);
using Fn_Codec_delete               = media_status_t   (*)(AMediaCodec*);
using Fn_Codec_flush                = media_status_t   (*)(AMediaCodec*);
using Fn_Codec_getInputBuffer       = uint8_t*         (*)(AMediaCodec*, size_t, size_t*);
using Fn_Codec_getOutputBuffer      = uint8_t*         (*)(AMediaCodec*, size_t, size_t*);
using Fn_Codec_dequeueInputBuffer   = ssize_t          (*)(AMediaCodec*, int64_t);
using Fn_Codec_queueInputBuffer     = media_status_t   (*)(AMediaCodec*, size_t, off_t, size_t, uint64_t, uint32_t);
using Fn_Codec_dequeueOutputBuffer  = ssize_t          (*)(AMediaCodec*, AMediaCodecBufferInfo*, int64_t);
using Fn_Codec_releaseOutputBuffer  = media_status_t   (*)(AMediaCodec*, size_t, bool);
using Fn_Codec_getOutputFormat      = AMediaFormat*    (*)(AMediaCodec*);

struct Api {
    Fn_Extractor_new              Extractor_new = nullptr;
    Fn_Extractor_delete           Extractor_delete = nullptr;
    Fn_Extractor_setDataSourceFd  Extractor_setDataSourceFd = nullptr;
    Fn_Extractor_getTrackCount    Extractor_getTrackCount = nullptr;
    Fn_Extractor_getTrackFormat   Extractor_getTrackFormat = nullptr;
    Fn_Extractor_selectTrack      Extractor_selectTrack = nullptr;
    Fn_Extractor_readSampleData   Extractor_readSampleData = nullptr;
    Fn_Extractor_advance          Extractor_advance = nullptr;
    Fn_Extractor_getSampleTime    Extractor_getSampleTime = nullptr;
    Fn_Format_delete              Format_delete = nullptr;
    Fn_Format_getInt32            Format_getInt32 = nullptr;
    Fn_Format_getString           Format_getString = nullptr;
    Fn_Codec_createDecoderByType  Codec_createDecoderByType = nullptr;
    Fn_Codec_configure            Codec_configure = nullptr;
    Fn_Codec_start                Codec_start = nullptr;
    Fn_Codec_stop                 Codec_stop = nullptr;
    Fn_Codec_delete               Codec_delete = nullptr;
    Fn_Codec_flush                Codec_flush = nullptr;
    Fn_Codec_getInputBuffer       Codec_getInputBuffer = nullptr;
    Fn_Codec_getOutputBuffer      Codec_getOutputBuffer = nullptr;
    Fn_Codec_dequeueInputBuffer   Codec_dequeueInputBuffer = nullptr;
    Fn_Codec_queueInputBuffer     Codec_queueInputBuffer = nullptr;
    Fn_Codec_dequeueOutputBuffer  Codec_dequeueOutputBuffer = nullptr;
    Fn_Codec_releaseOutputBuffer  Codec_releaseOutputBuffer = nullptr;
    Fn_Codec_getOutputFormat      Codec_getOutputFormat = nullptr;
    void* lib = nullptr;
    bool  ready = false;
    bool  triedLoad = false;
};
static Api g;

static const int32_t AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM = 4;
static const ssize_t AMEDIACODEC_INFO_TRY_AGAIN_LATER       = -1;
static const ssize_t AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED = -2;

static char g_tempDir[512] = "/data/local/tmp";

#define LOAD_SYM(field, name) do { \
    g.field = (decltype(g.field))dlsym(g.lib, name); \
    if (!g.field) { LOGE("Ogg: missing symbol '%s' in libmediandk.so — .ogg playback unavailable", name); ok = false; } \
} while (0)

static bool ensureApi() {
    if (g.triedLoad) return g.ready;
    g.triedLoad = true;
    g.lib = dlopen("libmediandk.so", RTLD_NOW | RTLD_LOCAL);
    if (!g.lib) { LOGE("Ogg: dlopen(libmediandk.so) failed: %s — .ogg files will not play", dlerror()); return false; }
    bool ok = true;
    LOAD_SYM(Extractor_new,             "AMediaExtractor_new");
    LOAD_SYM(Extractor_delete,          "AMediaExtractor_delete");
    LOAD_SYM(Extractor_setDataSourceFd, "AMediaExtractor_setDataSourceFd");
    LOAD_SYM(Extractor_getTrackCount,   "AMediaExtractor_getTrackCount");
    LOAD_SYM(Extractor_getTrackFormat,  "AMediaExtractor_getTrackFormat");
    LOAD_SYM(Extractor_selectTrack,     "AMediaExtractor_selectTrack");
    LOAD_SYM(Extractor_readSampleData,  "AMediaExtractor_readSampleData");
    LOAD_SYM(Extractor_advance,         "AMediaExtractor_advance");
    LOAD_SYM(Extractor_getSampleTime,   "AMediaExtractor_getSampleTime");
    LOAD_SYM(Format_delete,             "AMediaFormat_delete");
    LOAD_SYM(Format_getInt32,           "AMediaFormat_getInt32");
    LOAD_SYM(Format_getString,          "AMediaFormat_getString");
    LOAD_SYM(Codec_createDecoderByType, "AMediaCodec_createDecoderByType");
    LOAD_SYM(Codec_configure,           "AMediaCodec_configure");
    LOAD_SYM(Codec_start,               "AMediaCodec_start");
    LOAD_SYM(Codec_stop,                "AMediaCodec_stop");
    LOAD_SYM(Codec_delete,              "AMediaCodec_delete");
    LOAD_SYM(Codec_flush,               "AMediaCodec_flush");
    LOAD_SYM(Codec_getInputBuffer,      "AMediaCodec_getInputBuffer");
    LOAD_SYM(Codec_getOutputBuffer,     "AMediaCodec_getOutputBuffer");
    LOAD_SYM(Codec_dequeueInputBuffer,  "AMediaCodec_dequeueInputBuffer");
    LOAD_SYM(Codec_queueInputBuffer,    "AMediaCodec_queueInputBuffer");
    LOAD_SYM(Codec_dequeueOutputBuffer, "AMediaCodec_dequeueOutputBuffer");
    LOAD_SYM(Codec_releaseOutputBuffer, "AMediaCodec_releaseOutputBuffer");
    LOAD_SYM(Codec_getOutputFormat,     "AMediaCodec_getOutputFormat");
    g.ready = ok;
    if (ok) LOGI("Ogg: libmediandk.so loaded, decoder ready");
    return g.ready;
}

} // anonymous namespace

void setTempDir(const char* dir) {
    if (dir && dir[0]) { strncpy(g_tempDir, dir, sizeof(g_tempDir) - 1); g_tempDir[sizeof(g_tempDir) - 1] = '\0'; }
}

bool available() { return ensureApi(); }

uint8_t* decode(const uint8_t* data, size_t size, int* outChannels, int* outSampleRate, uint32_t* outBytes) {
    if (!ensureApi()) return nullptr;
    if (!data || size < 4) return nullptr;

    // AMediaExtractor reads from a file descriptor, not a memory buffer — the
    // asset (already fully read into `data` by the caller) is written to one
    // small temp file and reopened. Cheap and simple; ogg files here are short
    // sound effects / music, not something decoded every frame.
    char path[600];
    snprintf(path, sizeof(path), "%s/dec_%d.ogg", g_tempDir, (int)getpid());
    FILE* f = fopen(path, "wb");
    if (!f) { LOGE("Ogg: cannot write temp file '%s' (mkdir it first?)", path); return nullptr; }
    fwrite(data, 1, size, f);
    fclose(f);
    int fd = open(path, O_RDONLY);
    if (fd < 0) { LOGE("Ogg: cannot reopen temp file '%s'", path); remove(path); return nullptr; }

    uint8_t* result = nullptr;
    AMediaExtractor* ex = g.Extractor_new();
    AMediaCodec* codec = nullptr;
    if (!ex || g.Extractor_setDataSourceFd(ex, fd, 0, (int64_t)size) != 0) {
        LOGE("Ogg: AMediaExtractor_setDataSourceFd failed");
        goto cleanup;
    }
    {
        size_t trackCount = g.Extractor_getTrackCount(ex);
        int trackIdx = -1;
        AMediaFormat* fmt = nullptr;
        for (size_t i = 0; i < trackCount; i++) {
            AMediaFormat* f2 = g.Extractor_getTrackFormat(ex, i);
            const char* mime = nullptr;
            if (f2 && g.Format_getString(f2, "mime", &mime) && mime && !strncmp(mime, "audio/", 6)) { trackIdx = (int)i; fmt = f2; break; }
            if (f2) g.Format_delete(f2);
        }
        if (trackIdx < 0) { LOGE("Ogg: no audio track found (not a valid .ogg?)"); goto cleanup; }
        g.Extractor_selectTrack(ex, (size_t)trackIdx);

        const char* mime = nullptr; g.Format_getString(fmt, "mime", &mime);
        int32_t sr = 0, ch = 0;
        g.Format_getInt32(fmt, "sample-rate", &sr);
        g.Format_getInt32(fmt, "channel-count", &ch);
        if (sr <= 0 || ch <= 0) { LOGE("Ogg: track format missing sample-rate/channel-count"); g.Format_delete(fmt); goto cleanup; }

        codec = g.Codec_createDecoderByType(mime ? mime : "audio/vorbis");
        if (!codec) { LOGE("Ogg: no system decoder for mime '%s'", mime ? mime : "?"); g.Format_delete(fmt); goto cleanup; }
        if (g.Codec_configure(codec, fmt, nullptr, nullptr, 0) != 0) { LOGE("Ogg: AMediaCodec_configure failed"); g.Format_delete(fmt); goto cleanup; }
        g.Format_delete(fmt);
        if (g.Codec_start(codec) != 0) { LOGE("Ogg: AMediaCodec_start failed"); goto cleanup; }

        std::vector<uint8_t> pcm; pcm.reserve(1 << 20);
        bool inputDone = false, outputDone = false;
        int actualCh = ch, actualSr = sr;
        const int64_t kTimeoutUs = 20000;
        int stallGuard = 0;
        while (!outputDone && stallGuard < 200000) {
            stallGuard++;
            if (!inputDone) {
                ssize_t inIdx = g.Codec_dequeueInputBuffer(codec, kTimeoutUs);
                if (inIdx >= 0) {
                    size_t cap = 0;
                    uint8_t* inBuf = g.Codec_getInputBuffer(codec, (size_t)inIdx, &cap);
                    ssize_t got = inBuf ? g.Extractor_readSampleData(ex, inBuf, cap) : -1;
                    if (got < 0) {
                        g.Codec_queueInputBuffer(codec, (size_t)inIdx, 0, 0, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
                        inputDone = true;
                    } else {
                        int64_t pts = g.Extractor_getSampleTime(ex);
                        g.Codec_queueInputBuffer(codec, (size_t)inIdx, 0, (size_t)got, (uint64_t)(pts < 0 ? 0 : pts), 0);
                        g.Extractor_advance(ex);
                    }
                }
            }
            AMediaCodecBufferInfo info{};
            ssize_t outIdx = g.Codec_dequeueOutputBuffer(codec, &info, kTimeoutUs);
            if (outIdx >= 0) {
                size_t cap = 0;
                uint8_t* outBuf = g.Codec_getOutputBuffer(codec, (size_t)outIdx, &cap);
                if (outBuf && info.size > 0) pcm.insert(pcm.end(), outBuf + info.offset, outBuf + info.offset + info.size);
                bool eos = (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != 0;
                g.Codec_releaseOutputBuffer(codec, (size_t)outIdx, false);
                if (eos) outputDone = true;
            } else if (outIdx == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
                AMediaFormat* of = g.Codec_getOutputFormat(codec);
                if (of) {
                    int32_t sr2 = 0, ch2 = 0;
                    if (g.Format_getInt32(of, "sample-rate", &sr2) && sr2 > 0) actualSr = sr2;
                    if (g.Format_getInt32(of, "channel-count", &ch2) && ch2 > 0) actualCh = ch2;
                    g.Format_delete(of);
                }
            } else if (outIdx != AMEDIACODEC_INFO_TRY_AGAIN_LATER && outIdx != -3 /* buffers-changed, deprecated */) {
                // Unexpected negative code — stop rather than spin.
                break;
            }
        }
        if (pcm.empty()) { LOGE("Ogg: decode produced 0 bytes"); goto cleanup; }

        result = (uint8_t*)malloc(pcm.size());
        if (result) {
            memcpy(result, pcm.data(), pcm.size());
            *outChannels = actualCh; *outSampleRate = actualSr; *outBytes = (uint32_t)pcm.size();
        }
    }

cleanup:
    if (codec) { g.Codec_stop(codec); g.Codec_delete(codec); }
    if (ex) g.Extractor_delete(ex);
    close(fd);
    remove(path);
    return result;
}

} // namespace OggDecoder
