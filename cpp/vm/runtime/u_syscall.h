#ifndef U_SYSCALL_H
#define U_SYSCALL_H

#if !defined(__linux__)
#error "u_syscall.h only targets Linux"
#endif

#if !defined(__x86_64__) && !defined(__i386__) && !defined(__aarch64__) && !defined(__arm__)
#error "u_syscall.h supports x86_64, i386, aarch64, and arm (32-bit) only"
#endif

namespace u {

typedef __UINT8_TYPE__   u8;
typedef __UINT16_TYPE__  u16;
typedef __UINT32_TYPE__  u32;
typedef __UINT64_TYPE__  u64;
typedef __INT8_TYPE__    i8;
typedef __INT16_TYPE__   i16;
typedef __INT32_TYPE__   i32;
typedef __INT64_TYPE__   i64;
typedef __SIZE_TYPE__    usize;
typedef __PTRDIFF_TYPE__ isize;

typedef usize uword;

static_assert(sizeof(void*) == sizeof(usize), "pointer/usize width mismatch");

#if defined(__x86_64__) || defined(__aarch64__)
constexpr bool U_IS_64BIT = true;
#else
constexpr bool U_IS_64BIT = false;
#endif

enum : i32 {
    U_PROT_NONE  = 0x0,
    U_PROT_READ  = 0x1,
    U_PROT_WRITE = 0x2,
    U_PROT_EXEC  = 0x4,
};

enum : i32 {
    U_MAP_SHARED    = 0x01,
    U_MAP_PRIVATE   = 0x02,
    U_MAP_FIXED     = 0x10,
    U_MAP_ANONYMOUS = 0x20,
};

enum : i32 {
    U_O_RDONLY = 0x0000,
    U_O_WRONLY = 0x0001,
    U_O_RDWR   = 0x0002,
    U_O_CREAT  = 0x0040,
    U_O_TRUNC  = 0x0200,
    U_O_APPEND = 0x0400,
};

constexpr i32 AT_FDCWD = -100;

#if defined(__x86_64__)
enum : u64 {
    U_SYS_read = 0, U_SYS_write = 1, U_SYS_open = 2, U_SYS_close = 3,
    U_SYS_mmap = 9, U_SYS_munmap = 11, U_SYS_brk = 12,
    U_SYS_nanosleep = 35, U_SYS_getpid = 39,
    U_SYS_exit = 60, U_SYS_exit_group = 231,
};

inline isize syscall0(isize n) {
    isize ret;
    asm volatile ("syscall" : "=a"(ret) : "a"(n) : "rcx", "r11", "memory");
    return ret;
}
inline isize syscall1(isize n, isize a1) {
    isize ret;
    asm volatile ("syscall" : "=a"(ret) : "a"(n), "D"(a1) : "rcx", "r11", "memory");
    return ret;
}
inline isize syscall2(isize n, isize a1, isize a2) {
    isize ret;
    asm volatile ("syscall" : "=a"(ret) : "a"(n), "D"(a1), "S"(a2) : "rcx", "r11", "memory");
    return ret;
}
inline isize syscall3(isize n, isize a1, isize a2, isize a3) {
    isize ret;
    asm volatile ("syscall" : "=a"(ret) : "a"(n), "D"(a1), "S"(a2), "d"(a3) : "rcx", "r11", "memory");
    return ret;
}
inline isize syscall4(isize n, isize a1, isize a2, isize a3, isize a4) {
    isize ret;
    register isize r10 asm("r10") = a4;
    asm volatile ("syscall" : "=a"(ret) : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10) : "rcx", "r11", "memory");
    return ret;
}
inline isize syscall5(isize n, isize a1, isize a2, isize a3, isize a4, isize a5) {
    isize ret;
    register isize r10 asm("r10") = a4;
    register isize r8  asm("r8")  = a5;
    asm volatile ("syscall" : "=a"(ret) : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10), "r"(r8) : "rcx", "r11", "memory");
    return ret;
}
inline isize syscall6(isize n, isize a1, isize a2, isize a3, isize a4, isize a5, isize a6) {
    isize ret;
    register isize r10 asm("r10") = a4;
    register isize r8  asm("r8")  = a5;
    register isize r9  asm("r9")  = a6;
    asm volatile ("syscall" : "=a"(ret) : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
    return ret;
}

inline void* sys_mmap(void* addr, usize length, i32 prot, i32 flags, i32 fd, isize offset) {
    return (void*)syscall6(U_SYS_mmap, (isize)addr, (isize)length, prot, flags, fd, offset);
}
inline isize sys_open(const char* path, i32 flags, i32 mode) {
    return syscall3(U_SYS_open, (isize)path, flags, mode);
}

#elif defined(__i386__)
enum : u32 {
    U_SYS_exit = 1, U_SYS_read = 3, U_SYS_write = 4, U_SYS_open = 5, U_SYS_close = 6,
    U_SYS_brk = 45, U_SYS_munmap = 91,
    U_SYS_nanosleep = 162, U_SYS_mmap2 = 192,
    U_SYS_exit_group = 252,
    U_SYS_getpid = 20,
};

inline isize syscall0(isize n) {
    isize ret;
    asm volatile ("int $0x80" : "=a"(ret) : "a"(n) : "memory");
    return ret;
}
inline isize syscall1(isize n, isize a1) {
    isize ret;
    asm volatile ("int $0x80" : "=a"(ret) : "a"(n), "b"(a1) : "memory");
    return ret;
}
inline isize syscall2(isize n, isize a1, isize a2) {
    isize ret;
    asm volatile ("int $0x80" : "=a"(ret) : "a"(n), "b"(a1), "c"(a2) : "memory");
    return ret;
}
inline isize syscall3(isize n, isize a1, isize a2, isize a3) {
    isize ret;
    asm volatile ("int $0x80" : "=a"(ret) : "a"(n), "b"(a1), "c"(a2), "d"(a3) : "memory");
    return ret;
}
inline isize syscall4(isize n, isize a1, isize a2, isize a3, isize a4) {
    isize ret;
    asm volatile ("int $0x80" : "=a"(ret) : "a"(n), "b"(a1), "c"(a2), "d"(a3), "S"(a4) : "memory");
    return ret;
}
inline isize syscall5(isize n, isize a1, isize a2, isize a3, isize a4, isize a5) {
    isize ret;
    asm volatile ("int $0x80" : "=a"(ret) : "a"(n), "b"(a1), "c"(a2), "d"(a3), "S"(a4), "D"(a5) : "memory");
    return ret;
}
inline isize syscall6(isize n, isize a1, isize a2, isize a3, isize a4, isize a5, isize a6) {
    isize ret;
    asm volatile (
        "pushl %%ebp\n\t"
        "movl %7, %%ebp\n\t"
        "int $0x80\n\t"
        "popl %%ebp\n\t"
        : "=a"(ret)
        : "a"(n), "b"(a1), "c"(a2), "d"(a3), "S"(a4), "D"(a5), "g"(a6)
        : "memory"
    );
    return ret;
}

inline void* sys_mmap(void* addr, usize length, i32 prot, i32 flags, i32 fd, isize offset) {
    return (void*)syscall6(U_SYS_mmap2, (isize)addr, (isize)length, prot, flags, fd, offset >> 12);
}
inline isize sys_open(const char* path, i32 flags, i32 mode) {
    return syscall3(U_SYS_open, (isize)path, flags, mode);
}

#elif defined(__aarch64__)
enum : u64 {
    U_SYS_openat = 56, U_SYS_close = 57,
    U_SYS_read = 63, U_SYS_write = 64,
    U_SYS_brk = 214, U_SYS_munmap = 215, U_SYS_mmap = 222,
    U_SYS_nanosleep = 101, U_SYS_getpid = 172,
    U_SYS_exit = 93, U_SYS_exit_group = 94,
};

inline isize syscall0(isize n) {
    register isize x8 asm("x8") = n;
    register isize x0 asm("x0");
    asm volatile ("svc #0" : "=r"(x0) : "r"(x8) : "memory", "cc");
    return x0;
}
inline isize syscall1(isize n, isize a1) {
    register isize x8 asm("x8") = n;
    register isize x0 asm("x0") = a1;
    asm volatile ("svc #0" : "+r"(x0) : "r"(x8) : "memory", "cc");
    return x0;
}
inline isize syscall2(isize n, isize a1, isize a2) {
    register isize x8 asm("x8") = n;
    register isize x0 asm("x0") = a1;
    register isize x1 asm("x1") = a2;
    asm volatile ("svc #0" : "+r"(x0) : "r"(x1), "r"(x8) : "memory", "cc");
    return x0;
}
inline isize syscall3(isize n, isize a1, isize a2, isize a3) {
    register isize x8 asm("x8") = n;
    register isize x0 asm("x0") = a1;
    register isize x1 asm("x1") = a2;
    register isize x2 asm("x2") = a3;
    asm volatile ("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x8) : "memory", "cc");
    return x0;
}
inline isize syscall4(isize n, isize a1, isize a2, isize a3, isize a4) {
    register isize x8 asm("x8") = n;
    register isize x0 asm("x0") = a1;
    register isize x1 asm("x1") = a2;
    register isize x2 asm("x2") = a3;
    register isize x3 asm("x3") = a4;
    asm volatile ("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3), "r"(x8) : "memory", "cc");
    return x0;
}
inline isize syscall5(isize n, isize a1, isize a2, isize a3, isize a4, isize a5) {
    register isize x8 asm("x8") = n;
    register isize x0 asm("x0") = a1;
    register isize x1 asm("x1") = a2;
    register isize x2 asm("x2") = a3;
    register isize x3 asm("x3") = a4;
    register isize x4 asm("x4") = a5;
    asm volatile ("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x8) : "memory", "cc");
    return x0;
}
inline isize syscall6(isize n, isize a1, isize a2, isize a3, isize a4, isize a5, isize a6) {
    register isize x8 asm("x8") = n;
    register isize x0 asm("x0") = a1;
    register isize x1 asm("x1") = a2;
    register isize x2 asm("x2") = a3;
    register isize x3 asm("x3") = a4;
    register isize x4 asm("x4") = a5;
    register isize x5 asm("x5") = a6;
    asm volatile ("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5), "r"(x8) : "memory", "cc");
    return x0;
}

inline void* sys_mmap(void* addr, usize length, i32 prot, i32 flags, i32 fd, isize offset) {
    return (void*)syscall6(U_SYS_mmap, (isize)addr, (isize)length, prot, flags, fd, offset);
}
inline isize sys_open(const char* path, i32 flags, i32 mode) {
    return syscall4(U_SYS_openat, AT_FDCWD, (isize)path, flags, mode);
}

#elif defined(__arm__)
enum : u32 {
    U_SYS_exit = 1, U_SYS_read = 3, U_SYS_write = 4, U_SYS_open = 5, U_SYS_close = 6,
    U_SYS_brk = 45, U_SYS_munmap = 91,
    U_SYS_nanosleep = 162, U_SYS_mmap2 = 192,
    U_SYS_getpid = 20,
    U_SYS_exit_group = 248,
};

inline isize syscall0(isize n) {
    register isize r7 asm("r7") = n;
    register isize r0 asm("r0");
    asm volatile ("svc #0" : "=r"(r0) : "r"(r7) : "memory");
    return r0;
}
inline isize syscall1(isize n, isize a1) {
    register isize r7 asm("r7") = n;
    register isize r0 asm("r0") = a1;
    asm volatile ("svc #0" : "+r"(r0) : "r"(r7) : "memory");
    return r0;
}
inline isize syscall2(isize n, isize a1, isize a2) {
    register isize r7 asm("r7") = n;
    register isize r0 asm("r0") = a1;
    register isize r1 asm("r1") = a2;
    asm volatile ("svc #0" : "+r"(r0) : "r"(r1), "r"(r7) : "memory");
    return r0;
}
inline isize syscall3(isize n, isize a1, isize a2, isize a3) {
    register isize r7 asm("r7") = n;
    register isize r0 asm("r0") = a1;
    register isize r1 asm("r1") = a2;
    register isize r2 asm("r2") = a3;
    asm volatile ("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
    return r0;
}
inline isize syscall4(isize n, isize a1, isize a2, isize a3, isize a4) {
    register isize r7 asm("r7") = n;
    register isize r0 asm("r0") = a1;
    register isize r1 asm("r1") = a2;
    register isize r2 asm("r2") = a3;
    register isize r3 asm("r3") = a4;
    asm volatile ("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r7) : "memory");
    return r0;
}
inline isize syscall5(isize n, isize a1, isize a2, isize a3, isize a4, isize a5) {
    register isize r7 asm("r7") = n;
    register isize r0 asm("r0") = a1;
    register isize r1 asm("r1") = a2;
    register isize r2 asm("r2") = a3;
    register isize r3 asm("r3") = a4;
    register isize r4 asm("r4") = a5;
    asm volatile ("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r7) : "memory");
    return r0;
}
inline isize syscall6(isize n, isize a1, isize a2, isize a3, isize a4, isize a5, isize a6) {
    register isize r7 asm("r7") = n;
    register isize r0 asm("r0") = a1;
    register isize r1 asm("r1") = a2;
    register isize r2 asm("r2") = a3;
    register isize r3 asm("r3") = a4;
    register isize r4 asm("r4") = a5;
    register isize r5 asm("r5") = a6;
    asm volatile ("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r7) : "memory");
    return r0;
}

inline void* sys_mmap(void* addr, usize length, i32 prot, i32 flags, i32 fd, isize offset) {
    return (void*)syscall6(U_SYS_mmap2, (isize)addr, (isize)length, prot, flags, fd, offset >> 12);
}
inline isize sys_open(const char* path, i32 flags, i32 mode) {
    return syscall3(U_SYS_open, (isize)path, flags, mode);
}

#endif

inline isize sys_read(i32 fd, void* buf, usize count) {
    return syscall3(U_SYS_read, fd, (isize)buf, (isize)count);
}
inline isize sys_write(i32 fd, const void* buf, usize count) {
    return syscall3(U_SYS_write, fd, (isize)buf, (isize)count);
}
inline isize sys_close(i32 fd) {
    return syscall1(U_SYS_close, fd);
}
inline isize sys_munmap(void* addr, usize length) {
    return syscall2(U_SYS_munmap, (isize)addr, (isize)length);
}
inline void* sys_brk(void* addr) {
    return (void*)syscall1(U_SYS_brk, (isize)addr);
}
[[noreturn]] inline void sys_exit(i32 code) {
    syscall1(U_SYS_exit_group, code);
    __builtin_unreachable();
}
inline isize sys_nanosleep(const void* req, void* rem) {
    return syscall2(U_SYS_nanosleep, (isize)req, (isize)rem);
}
inline isize sys_getpid() {
    return syscall0(U_SYS_getpid);
}

inline bool sys_is_error(isize ret) {
    return ret < 0 && ret >= -4095;
}

}

#endif

