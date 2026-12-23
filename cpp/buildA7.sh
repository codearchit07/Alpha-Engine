#!/data/data/com.termux/files/usr/bin/bash
# =============================================================================
# buildA7.sh  —  Termux/Clang build script  (multi-threaded engine v2)
# =============================================================================
# Changes from v1:
#   • -pthread (engine/SimThread, AudioServiceThread)
#     (auto-collected via find — no manual list needed)
#   • Removed -lGLESv3 link target (symbols live in libGLESv2.so on Android)
#   • Added -lfreetype as STATIC via $FREETYPE_STATIC to avoid missing .so on device
# =============================================================================
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PREFIX="${PREFIX:-/data/data/com.termux/files/usr}"
OUT="$SCRIPT_DIR/libmain.so"
STUB_DIR="$SCRIPT_DIR/gles_stub"

# ── Freetype static archive (must NOT be a shared .so on device) ─────────────
FREETYPE_STATIC="$HOME/ENGINE_BUILD/freetype-2.13.3/objs/.libs/libfreetype.a"
PNG_STATIC="$HOME/ENGINE_BUILD/libpng-1.6.43/libpng16.a"   # optional static png

# ── Find JNI headers ─────────────────────────────────────────────────────────
JNI_INCLUDE=""
for dir in "$PREFIX"/lib/jvm/*/include; do
    [ -f "$dir/jni.h" ] && JNI_INCLUDE="$dir" && break
done
[ -z "$JNI_INCLUDE" ] && echo -e "\e[31mERROR: jni.h not found. Run: pkg install openjdk-21\e[0m" && exit 1

echo -e "\e[36mJNI    : $JNI_INCLUDE\e[0m"
echo -e "\e[36mPREFIX : $PREFIX\e[0m"

[ ! -f "$SCRIPT_DIR/app/AndroidEntry.cpp" ] && echo -e "\e[31mERROR: app/AndroidEntry.cpp not found!\e[0m" && exit 1

# ── Build GLES / EGL stubs (link placeholders — real libs come from device) ──
mkdir -p "$STUB_DIR"
echo 'void __android_stub(){}' > "$STUB_DIR/stub.c"
clang -shared -Wl,-soname,libEGL.so     -o "$STUB_DIR/libEGL.so"     "$STUB_DIR/stub.c"
clang -shared -Wl,-soname,libGLESv2.so  -o "$STUB_DIR/libGLESv2.so"  "$STUB_DIR/stub.c"
clang -shared -Wl,-soname,libOpenSLES.so -o "$STUB_DIR/libOpenSLES.so" "$STUB_DIR/stub.c"
# NOTE: libGLESv3.so stub deliberately omitted — GLES3 symbols resolve via
# libGLESv2.so at runtime on Android 5+.  Linking GLESv3 causes a missing-lib
# crash on API 25 devices where libGLESv3.so does not exist.

echo -e "\e[1;95mStubs  : $STUB_DIR/{libEGL,libGLESv2,libOpenSLES}.so\e[0m"

# ── Incremental build ────────────────────────────────────────────────────────
# Each .cpp is compiled to its own .o under .build/obj/ and is only recompiled when it, or a header
# it includes (tracked with -MMD .d files) CHANGED CONTENT (md5, not timestamps), or when the compile flags change.
# Compiles run in parallel; the final link is the only step that always runs.
#   ./buildA7.sh          normal incremental build
#   ./buildA7.sh clean    wipe the cache and rebuild everything
#   JOBS=4 ./buildA7.sh   choose the number of parallel compiles (default: all cores)
#   FAST=1 ./buildA7.sh   -O0 dev build: much quicker compiles (flags change => full rebuild once)
BUILD_DIR="$SCRIPT_DIR/.build"
OBJ_DIR="$BUILD_DIR/obj"
[ "$1" = "clean" ] && rm -rf "$BUILD_DIR" && echo -e "\e[33mCache cleaned\e[0m"
mkdir -p "$OBJ_DIR"
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 4)}"

OPT="-O2"; [ -n "$FAST" ] && OPT="-O0"
GLDBG=""; [ -n "$GLCHECK" ] && GLDBG="-DALPHA_GL_CHECK"   # GLCHECK=1 ./buildA7.sh : glGetError after every wrapped GL call (slow, aborts on error)
DBGLOG="-DALPHA_DEBUG_LOG"; [ -n "$RELEASE" ] && DBGLOG=""   # RELEASE=1 ./buildA7.sh : no file log, no world-readable files
DEMOFLAG=""; [ -n "$GFXDEMO" ] && DEMOFLAG="-DALPHA_GFX_DEMO $GFXDEMO_DEFS"   # GFXDEMO=1 ./buildA7.sh : visual demo of the new graphics module instead of the game
CXXFLAGS=(
    -fPIC -std=c++17 $OPT $GLDBG $DBGLOG $DEMOFLAG -ffast-math -fvisibility=hidden
    -ffunction-sections -fdata-sections
    -DSTBI_NO_THREAD_LOCALS -D__ANDROID_API__=24 -pthread
    -I"$PREFIX/include" -I"$PREFIX/include/freetype2" -I"$SCRIPT_DIR"
    -I"$JNI_INCLUDE" -I"$JNI_INCLUDE/linux"
    -Wno-macro-redefined -Wno-nan-infinity-disabled
    -Wno-deprecated-literal-operator -Wno-unqualified-std-cast-call
)
# flags changed since the last build => every object is stale
FLAGS_SIG="$(clang++ --version | head -1) ${CXXFLAGS[*]}"
if [ "$(cat "$BUILD_DIR/flags.txt" 2>/dev/null)" != "$FLAGS_SIG" ]; then
    rm -f "$OBJ_DIR"/*.o "$OBJ_DIR"/*.d "$OBJ_DIR"/*.sig
    echo "$FLAGS_SIG" > "$BUILD_DIR/flags.txt"
fi

obj_of() { local rel="${1#$SCRIPT_DIR/}"; echo "$OBJ_DIR/${rel//\//__}.o"; }

# Staleness is decided by FILE CONTENT (md5), not by timestamps. Timestamps are unreliable here: files copied or
# unzipped onto the phone can carry a modification time OLDER than the last build, and a make-style "newer than
# the .o" test then silently keeps the old object (the new code is never compiled).
declare -A MD5
md5_of() {   # cached per run: each header is hashed once, however many sources include it
    local f="$1"
    if [ -z "${MD5[$f]}" ]; then MD5[$f]="$(md5sum "$f" 2>/dev/null | cut -d' ' -f1)"; fi
    echo "${MD5[$f]}"
}
# signature = hash of the source + every header it included last time (from the .d file)
sig_of() {
    local src="$1" dep="$2" f acc
    acc="$(md5_of "$src")"
    if [ -f "$dep" ]; then
        for f in $(sed -e 's/\\$//' -e 's/^[^:]*://' "$dep" | tr ' ' '\n' | grep -v '^$' | sort -u); do
            [ -f "$f" ] && acc="$acc $(md5_of "$f")"
        done
    fi
    echo "$acc" | md5sum | cut -d' ' -f1
}
is_stale() {
    local src="$1" obj="$2" dep="${2%.o}.d" sigf="${2%.o}.sig"
    [ ! -f "$obj" ] && return 0
    [ ! -f "$dep" ] && return 0
    [ ! -f "$sigf" ] && return 0
    [ "$(sig_of "$src" "$dep")" != "$(cat "$sigf")" ] && return 0
    return 1
}
# record the signature AFTER a successful compile (the .d file now lists the headers actually used)
record_sig() { local src="$1" obj="$2"; sig_of "$src" "${obj%.o}.d" > "${obj%.o}.sig"; }

compile_one() {
    local src="$1" obj; obj="$(obj_of "$src")"
    echo -e "\e[34m  CXX ${src#$SCRIPT_DIR/}\e[0m"
    clang++ "${CXXFLAGS[@]}" -MMD -MP -c "$src" -o "$obj" || { echo -e "\e[31m  FAILED: ${src#$SCRIPT_DIR/}\e[0m"; return 1; }
}
export -f compile_one obj_of
export SCRIPT_DIR OBJ_DIR
export CXXFLAGS_STR="${CXXFLAGS[*]}"

mapfile -t ALL_SRC < <(find "$SCRIPT_DIR" -name "*.cpp" -not -path "$BUILD_DIR/*" | sort)
STALE=(); OBJS=()
for src in "${ALL_SRC[@]}"; do
    obj="$(obj_of "$src")"; OBJS+=("$obj")
    is_stale "$src" "$obj" && STALE+=("$src")
done
echo -e "\e[1;95mSources: ${#ALL_SRC[@]} total, ${#STALE[@]} to compile ($JOBS parallel)\e[0m"

if [ ${#STALE[@]} -gt 0 ]; then
    # bash arrays can't be exported: hand the flags to the workers as a string and re-split there
    printf '%s\n' "${STALE[@]}" | xargs -P "$JOBS" -I{} bash -c 'CXXFLAGS=($CXXFLAGS_STR); compile_one "$1"' _ {} \
        || { echo -e "\e[31mBuild failed — fix the errors above (finished objects are cached)\e[0m"; exit 1; }
fi

for src in "${STALE[@]}"; do record_sig "$src" "$(obj_of "$src")"; done

echo -ne "\e[95mLinking....\e[0m"
# STATIC_CXX=1 ./buildA7.sh  links libc++/libc++abi/libunwind INTO libmain.so instead of using the separate libc++_shared.so.
# Use it if a device crashes inside libc++_shared.so's exception unwinder (see docs/VM_UPGRADE.md, "Local patches").
CXX_LINK=()
[ -n "$STATIC_CXX" ] && CXX_LINK=(-static-libstdc++)
clang++ -shared -pthread "${CXX_LINK[@]}" "${OBJS[@]}" \
    -L"$STUB_DIR" -L"$SCRIPT_DIR/../static" \
    -Wl,-rpath,'$ORIGIN' -Wl,--gc-sections -Wl,--hash-style=both -Wl,--no-relax -Wl,--exclude-libs,ALL \
    -landroid -llog -lEGL -lGLESv2 -lOpenSLES -lz -lpthread \
    "$FREETYPE_STATIC" "$PNG_STATIC" \
    -o "$OUT"

echo -e "\n\e[95mCompiling Finished ✓\e[0m"

cp "$PREFIX/lib/libc++_shared.so" "$SCRIPT_DIR/libc++_shared.so"
echo -e "\e[36mCopied : libc++_shared.so → $SCRIPT_DIR/\e[0m"

# ── Verify DT_NEEDED — pthread should NOT appear (statically linked) ─────────
echo -e "\e[35mDT_NEEDED (libmain.so):\e[0m"
readelf -d "$OUT" | grep NEEDED | while read -r line; do
    echo -e "\e[32m$line\e[0m"
done

# ── Confirm no libfreetype or libGLESv3 in DT_NEEDED ─────────────────────────
if readelf -d "$OUT" | grep -q "libfreetype"; then
    echo -e "\e[31mWARNING: libfreetype.so in DT_NEEDED — device will crash if not present!\e[0m"
    echo -e "\e[31m         Use static link: FREETYPE_STATIC path above.\e[0m"
fi
if readelf -d "$OUT" | grep -q "libGLESv3"; then
    echo -e "\e[31mWARNING: libGLESv3.so in DT_NEEDED — will crash on API 25 devices!\e[0m"
fi

# ── Undefined symbol check ────────────────────────────────────────────────────
# Any undefined symbol that isn't from a known system .so will crash at dlopen.
echo -e "\e[35mUndefined symbols (should only be system libs):\e[0m"
nm -Du "$OUT" 2>/dev/null | awk '{print $3}' | sort -u | while read sym; do
    case "$sym" in
        __android_*|AAsset*|AAssetManager*|sl*|SL_*|gl*|GL*|egl*|EGL*|JNI*|inflate*|deflate*|z*) ;;
        *) echo -e "\e[33mUNRESOLVED: $sym\e[0m" ;;
    esac
done

# ── ABI detection ─────────────────────────────────────────────────────────────
ARCH=$(uname -m)
case "$ARCH" in
    aarch64) ABI="arm64-v8a"   ;;
    armv7l)  ABI="armeabi-v7a" ;;
    x86_64)  ABI="x86_64"      ;;
    *)       ABI="$ARCH"        ;;
esac

echo -e "\e[95m✓ Built: $OUT\e[0m"
echo -e "\e[95mCopy to app/src/main/jniLibs/$ABI/ :\e[0m"
echo -e "\e[95m  $SCRIPT_DIR/libmain.so\e[0m"
echo -e "\e[95m  $SCRIPT_DIR/libc++_shared.so\e[0m"
echo -e "\e[95m(freetype and png16 are now statically linked — no .so to copy)\e[0m"
