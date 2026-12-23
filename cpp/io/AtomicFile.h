// io/AtomicFile.h — crash- and race-safe replacement of a cache file (R-10).
// The data is written to a uniquely named temp file in the destination's directory, then renamed over the final path, so
// a reader (or a crash) sees either the old complete file or the new complete file, never a truncated one.
// POSIX only; no Android or GL dependency.
//   AtomicFile::Writer w;
//   if (!AtomicFile::open(path, w)) return false;
//   bool ok = fwrite(..., w.f) == ...;
//   ok = AtomicFile::commit(w, ok);          // closes w.f; renames on success, deletes the temp otherwise
// Guarantees: atomic against process crash and concurrent readers/writers. Not fsync'd, so a power loss may still leave
// an empty or short file; loaders keep validating headers and sizes and delete a file that fails.
#pragma once
#include <cstdio>

namespace AtomicFile {

struct Writer {
    FILE* f = nullptr;     // write here
    char tmp[704] = {0};   // temp path (same directory as dst)
    char dst[640] = {0};   // final path
};

// Creates the temp file (O_EXCL, unique per process and call). Returns false and leaves w.f null on failure
// (errno is preserved; ENAMETOOLONG when the path does not fit).
bool open(const char* path, Writer& w);

// Always closes w.f. If writeOk and the stream is clean: sets mode 0666 (publicly readable cache file, as before),
// renames over the final path and returns true. Otherwise removes the temp file, leaves any existing final file untouched
// and returns false.
bool commit(Writer& w, bool writeOk);

}  // namespace AtomicFile
