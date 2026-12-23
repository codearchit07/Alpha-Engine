
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <stdexcept>
#include <iostream>

namespace gscript {

static inline uint32_t adler32(const uint8_t* data, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; ++i) {
        a = (a + data[i]) % 65521;
        b = (b + a)       % 65521;
    }
    return (b << 16) | a;
}

struct BinWriter {
    std::vector<uint8_t> buf;

    void u8 (uint8_t  v) { buf.push_back(v); }
    void u16(uint16_t v) { u8(v & 0xFF); u8((v >> 8) & 0xFF); }
    void u32(uint32_t v) { u8(v&0xFF); u8((v>>8)&0xFF); u8((v>>16)&0xFF); u8((v>>24)&0xFF); }
    void u64(uint64_t v) { u32((uint32_t)(v & 0xFFFFFFFF)); u32((uint32_t)(v >> 32)); }
    void f64(double   v) { uint64_t bits; memcpy(&bits, &v, 8); u64(bits); }
    void i32(int32_t  v) { u32((uint32_t)v); }
    void i64(int64_t  v) { u64((uint64_t)v); }

    void str(const std::string& s) {
        u32((uint32_t)s.size());
        for (char c : s) u8((uint8_t)c);
    }
    void boolean(bool v) { u8(v ? 1 : 0); }

    // LEB128 unsigned varint / zigzag signed varint: small numbers take 1 byte.
    void uv(uint64_t v) { while (v >= 0x80) { u8((uint8_t)(v | 0x80)); v >>= 7; } u8((uint8_t)v); }
    void sv(int64_t v)  { uv(((uint64_t)v << 1) ^ (uint64_t)(v >> 63)); }
    void strv(const std::string& s) { uv(s.size()); buf.insert(buf.end(), s.begin(), s.end()); }

    template<class T>
    void vec32(const std::vector<T>&) = delete;

    void strVec(const std::vector<std::string>& v) {
        u32((uint32_t)v.size());
        for (auto& s : v) str(s);
    }
    void boolVec(const std::vector<bool>& v) {
        u32((uint32_t)v.size());
        for (bool b : v) u8(b ? 1 : 0);
    }

    void writeTo(std::ostream& os) const {
        os.write(reinterpret_cast<const char*>(buf.data()), (std::streamsize)buf.size());
    }
};

struct BinReader {
    const uint8_t* p;
    const uint8_t* end;

    explicit BinReader(const std::vector<uint8_t>& v)
        : p(v.data()), end(v.data() + v.size()) {}
    explicit BinReader(const uint8_t* data, size_t len)
        : p(data), end(data + len) {}

    void check(size_t n) const {
        if (p + n > end) throw std::runtime_error("BinReader: unexpected end of bytecode file");
    }

    uint8_t  u8()  { check(1); return *p++; }
    uint16_t u16() { uint16_t v = (uint16_t)(u8() | (u8() << 8)); return v; }
    uint32_t u32() { uint32_t v = u8(); v|=(uint32_t)u8()<<8; v|=(uint32_t)u8()<<16; v|=(uint32_t)u8()<<24; return v; }
    uint64_t u64() { uint64_t lo = u32(), hi = u32(); return lo | (hi << 32); }
    int32_t  i32() { return (int32_t)u32(); }
    int64_t  i64() { return (int64_t)u64(); }
    double   f64() { uint64_t bits = u64(); double v; memcpy(&v, &bits, 8); return v; }
    bool     boolean() { return u8() != 0; }

    uint64_t uv() {
        uint64_t v = 0; int shift = 0;
        for (;;) {
            uint8_t b = u8();
            v |= (uint64_t)(b & 0x7F) << shift;
            if (!(b & 0x80)) break;
            shift += 7;
            if (shift > 63) throw std::runtime_error("BinReader: bad varint in bytecode file");
        }
        return v;
    }
    uint32_t uv32() { return (uint32_t)uv(); }
    int64_t  sv() { uint64_t z = uv(); return (int64_t)(z >> 1) ^ -(int64_t)(z & 1); }
    std::string strv() {
        uint64_t len = uv();
        check((size_t)len);
        std::string s(reinterpret_cast<const char*>(p), (size_t)len);
        p += len;
        return s;
    }

    std::string str() {
        uint32_t len = u32();
        check(len);
        std::string s(reinterpret_cast<const char*>(p), len);
        p += len;
        return s;
    }
    std::vector<std::string> strVec() {
        uint32_t n = u32();
        std::vector<std::string> v(n);
        for (auto& s : v) s = str();
        return v;
    }
    std::vector<bool> boolVec() {
        uint32_t n = u32();
        std::vector<bool> v(n);
        for (size_t i = 0; i < n; ++i) v[i] = boolean();
        return v;
    }
};

}

