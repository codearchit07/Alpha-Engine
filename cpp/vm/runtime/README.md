# u_runtime

A tiny freestanding C++17 runtime for Linux with **no libc, no libstdc++,
no C++ standard library headers at all**. Every primitive (integers,
syscalls, memory, allocation, strings, vectors, I/O) is implemented from
scratch on top of raw syscalls and compiler builtins.

Supported architectures: **x86_64, i386 (x86-32), aarch64 (arm64), arm
(arm32/EABI)**.

## Files

| File            | What it gives you |
|-----------------|--------------------|
| `u_syscall.h`   | Raw syscall trampolines (inline asm) + fixed-width types, per-arch |
| `u_memory.h`    | `memcpy`/`memset`/`memmove`/`memcmp`/... using native-word SWAR tricks |
| `u_allocator.h` | `u_malloc`/`u_free`/`u_realloc`/`u_calloc`, plus `Arena` and `Pool` |
| `u_vector.h`    | `Vector<T>` - growable array, move semantics, `emplace_back` |
| `u_string.h`    | C-string helpers + `String` (operator+, split, trim, case conv, ...) |
| `u_stdout.h`    | Buffered output, Python-style `print(a, b, c, ...)`, `printf`-lite |
| `u_stdin.h`     | Buffered input: `read_line`, `read_token`, `read_i64`, raw reads |

## Verification status

- **x86_64** and **i386**: compiled and run-tested on this machine (real
  binaries executed, output verified byte-for-byte identical across both).
- **aarch64** and **arm32**: syscall numbers and register conventions were
  cross-checked against the kernel's own `arch/*/tools/syscall.tbl` /
  `unistd.h`, but no cross-compiler was available here to build and run
  them. Sanity-check on real hardware or under QEMU user-mode emulation
  before relying on them in production.

## Building

You need your own `_start` entry point - there's no libc startup code
(`crt1.o`) linked in. A minimal skeleton:

```cpp
#include "u_syscall.h"
#include "u_stdout.h"

extern "C" void _start() {
    u::out().println("hello from a libc-free binary");
    u::exit_flush(0); // flushes stdout, then calls sys_exit
}
```

### x86_64
```sh
g++ -std=c++17 -nostdlib -ffreestanding -fno-exceptions -fno-rtti \
    -fno-threadsafe-statics -o prog prog.cpp -e _start -static
```

### i386 (x86-32)
```sh
g++ -std=c++17 -m32 -nostdlib -ffreestanding -fno-exceptions -fno-rtti \
    -fno-threadsafe-statics -fno-pic -o prog prog.cpp -e _start -static
```
`-fno-pic` matters here: the i386 syscall wrappers clobber `ebx` directly,
which is the PIC/GOT base register under `-fPIC`.

### aarch64 (needs an aarch64 cross toolchain, e.g. `aarch64-linux-gnu-g++`)
```sh
aarch64-linux-gnu-g++ -std=c++17 -nostdlib -ffreestanding -fno-exceptions \
    -fno-rtti -fno-threadsafe-statics -o prog prog.cpp -e _start -static
```

### arm32 / EABI (needs an arm cross toolchain, e.g. `arm-linux-gnueabihf-g++`)
```sh
arm-linux-gnueabihf-g++ -std=c++17 -nostdlib -ffreestanding -fno-exceptions \
    -fno-rtti -fno-threadsafe-statics -o prog prog.cpp -e _start -static
```

## Design notes worth knowing

- **No global destructors.** `Stdout`/`Stdin` singletons use `constexpr`
  constructors and have no destructor, on purpose: a static-duration
  object with a non-trivial destructor pulls in `__cxa_atexit` from the
  C++ runtime, which this project avoids entirely. Call `u::exit_flush(code)`
  instead of a bare `u::sys_exit(code)` so buffered stdout isn't lost.
- **No `__udivdi3`/`__umoddi3`.** On 32-bit targets, dividing a 64-bit
  value by a plain `/` or `%` compiles to a call into libgcc, since x86-32
  and arm32 have no native 64-bit divide instruction. `itoa`/`utoa` avoid
  this with a hand-rolled base-65536 long division (`divmod64_small`) that
  only ever performs native 32-bit divides.
- **Placement `new` without `<new>`.** `u_vector.h` declares its own
  `operator new(size_t, void*)`/`operator delete(void*, void*)` overloads
  instead of including `<new>`, since that's a C++ library header.
- **Single-threaded.** The allocator, `Vector`, and `String` have no
  locking. Wrap them yourself if you need concurrent access.
