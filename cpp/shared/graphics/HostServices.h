// shared/graphics/HostServices.h — services a host application provides to a graphics instance. Everything optional.
// The host owns them and must keep them alive until the instance is destroyed. Callbacks follow the same rules as backend
// callbacks (GraphicsLifecycleContracts.md section 4): they are never made while the extension's state lock is held, and a
// call back into the graphics service from inside one is rejected as ReentrantCall. No job system yet (decision K-D6).
#pragma once
#include <cstdint>
#include "shared/graphics/GfxTypes.h"

namespace gfx {

enum class LogLevel : uint8_t { Debug, Info, Warn, Error };

class IHostLog {
public:
    virtual ~IHostLog() = default;
    virtual void log(LogLevel level, const char* message) = 0;   // message is valid only during the call
};

class IHostPlatform {
public:
    virtual ~IHostPlatform() = default;
    virtual int64_t nowMicros() = 0;   // monotonic clock; null platform = std::chrono::steady_clock
};

struct ByteBlock { const uint8_t* data = nullptr; uint64_t size = 0; };

// Pixel access is IAssetSource (existing); IHostAssets adds raw bytes for later mesh/font/shader-free data.
class IHostAssets : public IAssetSource {
public:
    virtual bool loadBytes(const char* /*key*/, ByteBlock& /*out*/) { return false; }
    virtual void endLoadBytes(const char* /*key*/) {}
};

struct HostServices {
    IHostAssets* assets = nullptr;
    IHostLog* log = nullptr;
    IHostPlatform* platform = nullptr;
};

}  // namespace gfx
