#!/bin/sh
# Builds and runs the standalone graphics host demo inside an INCLUDE SANDBOX: a temporary tree that contains a copy of
# cpp/shared/graphics, cpp/extension/graphics and examples/gfx_host_demo and nothing else. The compiler can see no Alpha
# Engine header and no engine source. The script then PROVES what the build used:
#   1. every non-system header the demo and the module reach (g++ -MM) lives inside the sandbox;
#   2. every module header compiles on its own (self-contained, no hidden include order);
#   3. no GL/EGL/Android/JNI/Vulkan system header and no BackendIdAccess use in the module or the demo (see the B5 note);
#   4. a negative self-test shows engine-module includes are rejected.
# THIS DEMO PROVES independent module construction and lifecycle execution (create, empty frames, context loss, shutdown).
# IT DOES NOT PROVE RENDERING: plans are empty and the NullBackend draws nothing.
# Usage: sh tools/build_gfx_standalone.sh [--keep]     (from the project root; CXX overrides the compiler; GFX_WERROR=0 drops -Werror)
set -eu
cd "$(dirname "$0")/.."
if [ -z "${CXX:-}" ]; then if command -v g++ >/dev/null 2>&1; then CXX=g++; else CXX=c++; fi; fi
TMP="${TMPDIR:-/tmp}"
SB="$(mktemp -d "$TMP/gfx_sandbox.XXXXXX")"
[ "${1:-}" = "--keep" ] || trap 'rm -rf "$SB"' EXIT
mkdir -p "$SB/cpp/shared" "$SB/cpp/extension" "$SB/demo"
cp -R cpp/shared/graphics "$SB/cpp/shared/graphics"
cp -R cpp/extension/graphics "$SB/cpp/extension/graphics"
cp examples/gfx_host_demo/*.cpp "$SB/demo/"
echo "sandbox: $SB"
echo "sandbox contents:"; (cd "$SB" && find . -type f | sort | sed 's/^/  /')
WERR="-Werror"; [ "${GFX_WERROR:-1}" = "0" ] && WERR=""
FLAGS="-std=c++17 -Wall -Wextra $WERR -pedantic -I$SB/cpp"
SRCS="$(find "$SB/cpp/extension/graphics" -name '*.cpp' | sort)"

echo "1. build: $CXX $FLAGS demo/main.cpp <extension .cpp files> -o demo_bin -pthread"
$CXX $FLAGS "$SB/demo/main.cpp" $SRCS -o "$SB/demo_bin" -pthread

echo "2. include set actually used (g++ -MM lists every non-system header; all must be inside the sandbox)"
$CXX $FLAGS -MM "$SB/demo/main.cpp" $SRCS | tr ' \\' '\n\n' | grep -E '\.(h|hpp)$' | sort -u > "$SB/used_headers.txt"
outside=$(grep -v "^$SB/" "$SB/used_headers.txt" || true)
[ -z "$outside" ] || { echo "HEADERS OUTSIDE THE SANDBOX:"; echo "$outside"; exit 1; }
sed "s#^$SB/#  #" "$SB/used_headers.txt"
echo "  ($(wc -l < "$SB/used_headers.txt" | tr -d ' ') headers, all inside the sandbox)"

echo "3. header self-containment: every module header compiles alone"
hdr_bad=0
for h in $(cd "$SB/cpp" && find shared/graphics extension/graphics -name '*.h' | sort); do
  printf '#include "%s"\nint main() { return 0; }\n' "$h" > "$SB/hdr.cpp"
  if $CXX -std=c++17 -Wall -Wextra -I"$SB/cpp" -fsyntax-only "$SB/hdr.cpp" 2>"$SB/hdr.err"; then :; else echo "  NOT SELF-CONTAINED: $h"; head -3 "$SB/hdr.err"; hdr_bad=1; fi
done
[ "$hdr_bad" = 0 ] || exit 1
echo "  all headers compile standalone"

if command -v ldd >/dev/null 2>&1; then echo "linked libraries:"; ldd "$SB/demo_bin" | sed 's/^/  /'; fi
echo "4. run:"
"$SB/demo_bin"

echo "5. source scan: GL/EGL/Android/JNI/Vulkan system headers, BackendIdAccess, raw-handle tricks"
if grep -RIn -E '^[[:space:]]*#[[:space:]]*include[[:space:]]*<(GLES|GL/|EGL|KHR/|android/|jni\.h|vulkan)' "$SB/cpp" "$SB/demo"; then echo "FORBIDDEN SYSTEM INCLUDE FOUND"; exit 1; fi
echo "  no GL/EGL/Android/JNI/Vulkan header"
if grep -RIn 'BackendIdAccess' "$SB/demo"; then echo "DEMO (a host) MUST NOT MINT OR READ BACKEND IDS"; exit 1; fi
echo "  demo does not use BackendIdAccess"
if grep -RIn -E 'memcpy|reinterpret_cast|bit_cast' "$SB/demo" "$SB/cpp/extension/graphics/GraphicsExtension.cpp" "$SB/cpp/extension/graphics/GraphicsInstance.cpp"; then echo "RAW REINTERPRETATION FOUND"; exit 1; fi
echo "  no memcpy/reinterpret_cast/bit_cast in the extension sources or the demo"

echo "6. negative self-test: the sandbox must reject engine-module includes (system headers are covered by the scan above)"
bad=0
for inc in '"world/World.h"' '"render/Renderer3D.h"' '"core/Batch.h"' '"app/AndroidEntry.h"' '"nodes/Node3D.h"'; do
  printf '#include %s\nint main() { return 0; }\n' "$inc" > "$SB/probe.cpp"
  if $CXX -std=c++17 -I"$SB/cpp" -fsyntax-only "$SB/probe.cpp" 2>/dev/null; then echo "  NOT REJECTED: $inc"; bad=1; else echo "  rejected: $inc"; fi
done
[ "$bad" = 0 ] || { echo "SANDBOX SELF-TEST FAILED"; exit 1; }
echo "STANDALONE BUILD OK (proves independent construction + lifecycle execution; NOT rendering)"
