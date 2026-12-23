# Stage 4.7 platform validation and compatibility report

**Status: GCC 13 / x86-64 Linux only.** Clang, the Android NDK, Termux and devices were NOT available in the environment that
produced this report; they are NOT VERIFIED. `tools/validate_gfx_platform.sh` produces the missing evidence when you run it.

## 1. What cpp/buildA7.sh really does (facts read from the script)
| Aspect | buildA7.sh | Consequence for the module |
|---|---|---|
| Compiler | `clang++` inside Termux (native build on the device, host == target) | Clang is the compiler that matters; GCC results are a proxy |
| Standard | `-std=c++17` | module is C++17 |
| Exceptions / RTTI | **neither `-fno-exceptions` nor `-fno-rtti`** are used: both ENABLED | a throwing backend is possible (handled by `PlanGuard`); the module also builds and passes its suites with both flags off (GCC) |
| Math | `-ffast-math` (+ `-Wno-nan-infinity-disabled`) | module has no NaN/inf logic (grep-verified by the validator); suites pass with `-ffast-math` |
| Optimisation / link | `-O2 -fPIC -fvisibility=hidden -ffunction-sections -fdata-sections`, `--gc-sections`, `--exclude-libs,ALL`, `-pthread` | no module symbol is exported; no NDEBUG (asserts are not used by the module) |
| API level | `-D__ANDROID_API__=24` | module uses no bionic API beyond libc/libc++/pthread; checked by symbol scan on objects |
| ABI | `uname -m` picks arm64-v8a / armeabi-v7a / x86_64 for the copy step only; the compiler targets the device | the module has no ABI-specific code; 32-bit ARM not tested |
| STL | `libc++_shared.so` (default) or `-static-libstdc++` via `STATIC_CXX=1` | module only uses header-only libc++ plus mutex/thread/atomic/chrono, all in libc++ |
| Sources | `find cpp -name '*.cpp'` | module `.cpp` files are picked up automatically; demo and tests live outside `cpp/` (validator checks) |
| Include path | `-I$PREFIX/include ... -I$SCRIPT_DIR` | module includes are `"shared/graphics/..."`, `"extension/graphics/..."` relative to `cpp/`; no collision with Termux headers known |
| Warnings | no `-Werror`, `-Wall` absent | clang-only warnings cannot break the real build; the validator reports them as WARN |

## 2. C++17 / library dependency review (module sources, excluding NullBackend)
Headers: `<algorithm> <array> <atomic> <chrono> <cstddef> <cstdint> <cstdio> <cstdlib> <functional> <map> <memory> <mutex> <new> <optional> <string> <thread> <type_traits> <utility> <vector>` (NullBackend adds `<set> <stdexcept>`, tests only). All are C++ standard library (rule B6 enforces this list).
| Feature | Where | NDK/libc++ note |
|---|---|---|
| `std::atomic<std::thread::id>` | re-entrancy owner | standard requires trivially copyable; libc++'s `thread::id` is. **Compiled only with GCC so far: first thing to confirm with clang** |
| `std::optional` | staged settings | header-only; with `-fno-exceptions` libc++ aborts instead of throwing (never reached: only `has_value`/`*` are used) |
| `std::mutex`, `std::lock_guard`, `std::this_thread::get_id` | locking | needs `-pthread` (present) |
| `std::chrono::steady_clock` | recreate timing | `clock_gettime`, any API level |
| `std::function` | event queue | works with RTTI on or off |
| `std::map` (custom key, `operator<`) | ResourcePins | header-only |
| `std::unique_ptr<unsigned char[]>`, `std::make_unique` | arena, factory | C++14 |
| `snprintf`, `abort` | logging, optional abort | bionic |
No `std::filesystem`, `std::pmr`, `std::variant`, `<regex>`, `thread_local`, `typeid`, `dynamic_cast`, `try/catch` or `throw` in the module.

## 3. Clang-specific hazards reviewed statically (proxy, NOT a Clang build)
| Hazard (clang diagnoses, gcc often does not) | Result |
|---|---|
| `-Wunused-private-field` | 53 private members, all used in the .cpp |
| `-Wmismatched-tags` (class vs struct forward declarations) | none |
| default member initialisers of a nested class used as default argument of the enclosing class | none |
| designated initialisers, other C++20 spellings | none |
| `std::atomic` of a non-trivial type | only `thread::id` (see above) |
| GCC-only flags or attributes in the module | none (`#pragma`, `__attribute__`, `__builtin` absent) |

## 4. Evidence produced here
GCC 13.3, x86-64: matrix of 8 configurations (plain, ASan, UBSan, TSan, release, buildA7-like, no-exceptions, buildA7+no-exceptions) over 6 suites, the standalone sandbox build, and `validate_gfx_platform.sh` (sample: `validation_sample_gcc13_x86_64.md`, 30 PASS, 0 FAIL, SKIP: clang, ndk). The validator's detectors were tested by seeding a drifting flag, NaN logic and a GL symbol: each produced a FAIL.

## 5. How to obtain the missing evidence
```
# On the phone, inside Termux (clang++ on aarch64, bionic): this executes the suites on ARM64
pkg install clang binutils            # llvm-nm optional
sh tools/validate_gfx_platform.sh --out validation_out_termux          # add GFX_SAN=1 if your clang ships sanitizer runtimes
# With an NDK on a desktop (cross-compile for arm64-v8a, API from buildA7.sh); a connected adb device runs the binaries
ANDROID_NDK_HOME=/path/to/ndk sh tools/validate_gfx_platform.sh --out validation_out_ndk
```
Send `validation_report.md` (and `validation_log.txt` if anything is FAIL/WARN). A PASS on `clang.*`, `ndk.*` or `device.*` lines is the only
basis for Clang, NDK or device claims. Even then, this validates the graphics module, not the full engine link (`buildA7.sh`, which
nothing here has run).

## 6. Residual risks
1. Clang untested: unknown clang-only diagnostics or library differences remain possible.
2. 32-bit ARM, x86 Android and other NDK versions are not covered by any script.
3. TSan/ASan evidence is x86-64 glibc; bionic sanitizer behaviour may differ.
4. `std::atomic<std::thread::id>` is standard-conforming but unverified under libc++/bionic.
5. The module's undefined-symbol list is checked for forbidden prefixes only, not matched against a bionic export list.
