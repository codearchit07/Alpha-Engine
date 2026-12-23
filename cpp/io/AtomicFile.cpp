#include "io/AtomicFile.h"
#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace AtomicFile {

bool open(const char* path, Writer& w) {
    w.f = nullptr;
    w.tmp[0] = w.dst[0] = '\0';
    if (!path || !*path) { errno = EINVAL; return false; }
    static std::atomic<unsigned> sCounter{0};
    const size_t n = std::strlen(path);
    if (n >= sizeof(w.dst)) { errno = ENAMETOOLONG; return false; }
    std::memcpy(w.dst, path, n + 1);
    const int len = std::snprintf(w.tmp, sizeof(w.tmp), "%s.tmp.%ld.%u", path, (long)getpid(), sCounter.fetch_add(1));
    if (len < 0 || (size_t)len >= sizeof(w.tmp)) { w.tmp[0] = w.dst[0] = '\0'; errno = ENAMETOOLONG; return false; }
    const int fd = ::open(w.tmp, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) { w.tmp[0] = w.dst[0] = '\0'; return false; }
    w.f = fdopen(fd, "wb");
    if (!w.f) { const int e = errno; ::close(fd); ::remove(w.tmp); w.tmp[0] = w.dst[0] = '\0'; errno = e; return false; }
    return true;
}

bool commit(Writer& w, bool writeOk) {
    if (!w.f) return false;
    bool ok = writeOk && std::fflush(w.f) == 0 && !std::ferror(w.f);
    if (std::fclose(w.f) != 0) ok = false;
    w.f = nullptr;
    if (ok) ok = ::chmod(w.tmp, 0666) == 0;
    if (ok) ok = std::rename(w.tmp, w.dst) == 0;
    if (!ok) { const int e = errno; ::remove(w.tmp); errno = e; }
    return ok;
}

}  // namespace AtomicFile
