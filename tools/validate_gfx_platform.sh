#!/bin/sh
# tools/validate_gfx_platform.sh — reproducible platform validation of the graphics module (Stage 4.7).
#
# Run it from the project root: on a desktop (gcc/clang), inside Termux on the phone (clang++, aarch64 bionic: host == target),
# or with an Android NDK (ANDROID_NDK_HOME) to cross-compile for arm64-v8a, optionally running on a device through adb.
# It NEVER reports PASS for something it did not run: missing compilers, NDK or device are SKIP lines and are listed in the
# report under "NOT VERIFIED".
#
#   sh tools/validate_gfx_platform.sh [--out DIR] [--quick]
#     GFX_QUICK=1   only the buildA7 flag set (skips plain and no-exceptions test runs)
#     GFX_API=24    Android API level for the NDK target (default: the value in buildA7.sh)
#     ANDROID_NDK_HOME / ANDROID_NDK_ROOT   NDK root (enables the cross-compile section)
#     GFX_ADB=adb   adb command (device run only if `adb devices` lists a device)
#
# Output: DIR/validation_report.md (summary), DIR/results.tsv, DIR/validation_log.txt (every command and its output).
set -u
cd "$(dirname "$0")/.."
OUT="${GFX_VALIDATION_OUT:-validation_out}"; QUICK="${GFX_QUICK:-0}"
while [ $# -gt 0 ]; do case "$1" in --out) OUT="$2"; shift 2 ;; --quick) QUICK=1; shift ;; *) echo "unknown option $1"; exit 2 ;; esac; done
rm -rf "$OUT"; mkdir -p "$OUT/obj"
LOG="$OUT/validation_log.txt"; RES="$OUT/results.tsv"; : > "$LOG"; : > "$RES"
TESTS="test_graphics_stage1 test_stage4_lifecycle test_stage46_contract test_stage46_audit test_stage461_hardening test_stage47_identity test_stage42_faults test_stage5_ui_recorder test_stage6_text test_stage7_scene test_stage82_upload test_stage82b_submit test_stage93a_env test_stage8_render test_stage94_sky test_stage95_streams test_stage97_post test_stage98_instancing"
EXTSRC="cpp/extension/graphics/GraphicsExtension.cpp cpp/extension/graphics/GraphicsInstance.cpp tools/gfx_ui_probe.cpp"   # the probe instantiates the header-only UI recorder

record() { printf '%s\t%s\t%s\n' "$1" "$2" "$3" >> "$RES"; printf '[%s] %s  %s\n' "$2" "$1" "$3"; }
logcmd() { { echo; echo "### $1"; shift; echo "\$ $*"; } >> "$LOG"; "$@" >> "$LOG" 2>&1; }

# ---------------------------------------------------------------- flags (mirror of buildA7.sh, see tools/gfx_a7_flags.txt)
flags_for() {   # family -> flags string
  awk -v fam="$1" '!/^#/ && NF==2 && ($1=="common" || $1==fam) {printf "%s ", $2}' tools/gfx_a7_flags.txt
}
A7API="$(sed -n 's/.*-D__ANDROID_API__=\([0-9]*\).*/\1/p' cpp/buildA7.sh | head -1)"; API="${GFX_API:-${A7API:-24}}"

# ---------------------------------------------------------------- environment
{
  echo "date: $(date -u +%Y-%m-%dT%H:%M:%SZ)"; echo "uname: $(uname -a)"
  echo "termux: $( [ -n "${TERMUX_VERSION:-}" ] || [ -d /data/data/com.termux/files/usr ] && echo yes || echo no)"
  echo "source fingerprint (shared/graphics + extension/graphics + backend): $(find cpp/shared/graphics cpp/extension/graphics cpp/backend -type f | sort | xargs sha256sum | sha256sum | cut -c1-16)"
} > "$OUT/env.txt"
ISTERMUX=no; { [ -n "${TERMUX_VERSION:-}" ] || [ -d /data/data/com.termux/files/usr ]; } && ISTERMUX=yes
ARCH="$(uname -m)"

# ---------------------------------------------------------------- 1. buildA7.sh audit (static)
echo "== buildA7.sh audit"
if grep -q -- '-fno-exceptions' cpp/buildA7.sh; then record "a7.exceptions" INFO "buildA7.sh passes -fno-exceptions"; else record "a7.exceptions" INFO "buildA7.sh does NOT pass -fno-exceptions: exceptions are ENABLED in the real build"; fi
if grep -q -- '-fno-rtti' cpp/buildA7.sh; then record "a7.rtti" INFO "buildA7.sh passes -fno-rtti"; else record "a7.rtti" INFO "buildA7.sh does NOT pass -fno-rtti: RTTI is ENABLED in the real build"; fi
record "a7.api" INFO "buildA7.sh defines __ANDROID_API__=$A7API (NDK section uses API $API)"
# GL backend: the UI shaders must stay identical to the legacy core/Batch.cpp ones (text compare, no compiler involved)
if command -v python3 >/dev/null 2>&1; then
  if python3 tools/check_gl_shader_parity.py . > "$OUT/gl_shader_parity.txt" 2>&1; then record "gl.shader-parity" PASS "UI vertex+fragment shaders identical to core/Batch.cpp"; else record "gl.shader-parity" FAIL "see gl_shader_parity.txt"; fi
else record "gl.shader-parity" SKIP "python3 not found"; fi
# 9.3b: the generated scene/shadow shader header must equal the legacy shaders (GFX_SHADER_DIR, default assets/shaders; SKIP when the folder is absent)
if command -v python3 >/dev/null 2>&1; then
  python3 tools/check_gl_scene_shader_parity.py "${GFX_SHADER_DIR:-assets/shaders}" > "$OUT/gl_scene_shader_parity.txt" 2>&1; rc=$?
  if [ $rc -eq 0 ]; then record "gl.scene-shader-parity" PASS "$(tail -1 "$OUT/gl_scene_shader_parity.txt")"
  elif [ $rc -eq 3 ]; then record "gl.scene-shader-parity" SKIP "shader directory not found (set GFX_SHADER_DIR or run from the project root with assets/shaders): scene shader parity NOT VERIFIED"
  else record "gl.scene-shader-parity" FAIL "see gl_scene_shader_parity.txt"; fi
else record "gl.scene-shader-parity" SKIP "python3 not found"; fi
grep -q -- '-ffast-math' cpp/buildA7.sh && record "a7.fastmath" INFO "buildA7.sh uses -ffast-math (module has no isnan/isinf/NaN logic; verified by grep below)"
if grep -n -E 'isnan|isinf|isfinite|numeric_limits|INFINITY|NAN' cpp/shared/graphics/*.h cpp/extension/graphics/*.h cpp/extension/graphics/*.cpp cpp/extension/graphics/*/*.h > "$OUT/nan_scan.txt"; then record "a7.nan-scan" FAIL "module contains NaN/inf logic that -ffast-math may remove (see nan_scan.txt)"; else record "a7.nan-scan" PASS "no NaN/inf logic in the module sources, so -ffast-math cannot change its behaviour"; fi
# drift: every flag token of the CXXFLAGS array must be mirrored in tools/gfx_a7_flags.txt (paths and STBI define are irrelevant)
awk '/^CXXFLAGS=\(/{f=1;next} f&&/^\)/{exit} f{print}' cpp/buildA7.sh | tr ' ' '\n' | grep '^-' | grep -v -e '^-I' -e '^-DSTBI' > "$OUT/a7_tokens.txt"
drift=""
while read -r tok; do grep -q -F -- " $tok" tools/gfx_a7_flags.txt || drift="$drift $tok"; done < "$OUT/a7_tokens.txt"
for tok in $(awk '!/^#/ && NF==2 && $2!="-DALPHA_DEBUG_LOG"{print $2}' tools/gfx_a7_flags.txt); do grep -q -F -- "$tok" cpp/buildA7.sh || drift="$drift (mirror-only:$tok)"; done
if [ -z "$drift" ]; then record "a7.flag-drift" PASS "tools/gfx_a7_flags.txt mirrors the CXXFLAGS of buildA7.sh"; else record "a7.flag-drift" FAIL "buildA7.sh and gfx_a7_flags.txt differ:$drift"; fi
# the module sources are collected by find under cpp/: confirm they sit inside it and no test/demo does
if find cpp -name '*.cpp' | grep -q -E 'gfx_host_demo|/tests/'; then record "a7.sources" FAIL "demo/test sources inside cpp/ would be linked into libmain.so"; else record "a7.sources" PASS "demo and tests live outside cpp/ (buildA7.sh finds every .cpp under cpp/); module .cpp files: $(echo $EXTSRC | wc -w)"; fi

# ---------------------------------------------------------------- 2. host-side compilers
build_set() {   # name cxx flags : compile the module objects + NullBackend probe with these flags
  name="$1"; cxx="$2"; flags="$3"; d="$OUT/obj/$name"; mkdir -p "$d"
  for src in $EXTSRC; do $cxx $flags -Icpp -c "$src" -o "$d/$(basename "$src" .cpp).o" >> "$LOG" 2>&1 || return 1; done
}
run_suites() {  # name cxx flags
  name="$1"; cxx="$2"; flags="$3"; d="$OUT/obj/$name"
  for t in $TESTS; do
    echo "### suite $t [$name]" >> "$LOG"
    if $cxx $flags -Icpp "tests/graphics/$t.cpp" "$d/GraphicsExtension.o" "$d/GraphicsInstance.o" -o "$d/$t" -pthread >> "$LOG" 2>&1; then
      res="$("$d/$t" 2>&1 | tail -2 | tr '\n' ' ')"; echo "$res" >> "$LOG"
      case "$res" in *" 0 failed"*) record "$name.$t" PASS "$res" ;; *) record "$name.$t" FAIL "$res" ;; esac
    else record "$name.$t" FAIL "build failed (see log)"; fi
  done
}
ui_parity() {  # name cxx flags : legacy core/Batch.cpp (fake GL) versus the UI recorder; needs the module objects of the same build set
  name="$1"; cxx="$2"; flags="$3"; d="$OUT/obj/$name"
  echo "### ui parity [$name]" >> "$LOG"
  if $cxx $flags -Icpp -Itests/batch/fakes -Itests/batch/fakes/android tests/batch/test_ui_recorder_parity.cpp cpp/core/Batch.cpp tests/batch/fakes/fake_gl.cpp "$d/GraphicsExtension.o" "$d/GraphicsInstance.o" -o "$d/ui_parity" -pthread >> "$LOG" 2>&1; then
    res="$("$d/ui_parity" 2>&1 | tail -1)"; echo "$res" >> "$LOG"
    case "$res" in *" 0 failed"*) record "$name.ui-parity" PASS "$res" ;; *) record "$name.ui-parity" FAIL "$res" ;; esac
  else record "$name.ui-parity" FAIL "build failed (see log)"; fi
}
gl_backend() {  # name cxx flags : the GL ES backend (cpp/backend/gl) against the fake GLES2, under the real extension; needs the module objects
  name="$1"; cxx="$2"; flags="$3"; d="$OUT/obj/$name"
  for pair in "test_stage91_gles:gl-backend" "test_stage92_ui:gl-ui" "test_stage93b_scene:gl-scene" "test_stage93c_skin:gl-skin" "test_stage94_sky_gl:gl-sky" "test_stage95_gl:gl-streams" "test_stage96_gl:gl-flat" "test_stage97_gl:gl-post" "test_stage98_gl:gl-instancing" "test_gfx_demo:gl-demo"; do
    t="${pair%%:*}"; rid="${pair##*:}"
    echo "### $t [$name]" >> "$LOG"
    xt=""; [ "$t" = test_gfx_demo ] && xt="-DALPHA_GFX_DEMO -iquote tests/gl/stubs cpp/app/GfxDemo.cpp"
    if $cxx $flags -Icpp -Itests/gl/fakes $xt "tests/gl/$t.cpp" cpp/backend/gl/GlesBackend.cpp tests/gl/fakes/fake_gles.cpp "$d/GraphicsExtension.o" "$d/GraphicsInstance.o" -o "$d/$t" -pthread >> "$LOG" 2>&1; then
      res="$("$d/$t" 2>&1 | tail -1)"; echo "$res" >> "$LOG"
      case "$res" in *" 0 failed"*) record "$name.$rid" PASS "$res" ;; *) record "$name.$rid" FAIL "$res" ;; esac
    else record "$name.$rid" FAIL "build failed (see log)"; fi
  done
}
object_independence() {  # name nm-cmd : undefined symbols of the module objects must not mention GL/EGL/Android/JNI
  name="$1"; nmc="$2"; d="$OUT/obj/$name"
  $nmc -u "$d/GraphicsExtension.o" "$d/GraphicsInstance.o" "$d/gfx_ui_probe.o" 2>/dev/null | awk '{print $NF}' | sort -u > "$d/undefined.txt"
  if grep -E '(^|_)(gl[A-Z]|egl[A-Z]|__android_|AAsset|JNI_|ANativeWindow|ASensor|slCreate|SL_)' "$d/undefined.txt" > "$d/forbidden.txt"; then record "$name.objects-independent" FAIL "module object references a forbidden symbol: $(head -3 "$d/forbidden.txt" | tr '\n' ' ')"
  else record "$name.objects-independent" PASS "no GL/EGL/Android/JNI/OpenSL symbol referenced by the module objects ($(wc -l < "$d/undefined.txt" | tr -d ' ') undefined symbols listed in obj/$name/undefined.txt)"; fi
}

HAVE_CLANG=no
seen=""
for cxx in clang++ g++ c++; do
  command -v "$cxx" >/dev/null 2>&1 || continue
  ver="$($cxx --version 2>&1 | head -1)"
  vkey="$(echo "$ver" | sed 's/^[^ ]* //; s/ /_/g')"           # same compiler under another command name (c++ -> g++) is tested once
  case " $seen " in *" $vkey "*) continue ;; esac; seen="$seen $vkey"
  case "$ver" in *clang*) fam=clang; HAVE_CLANG=yes ;; *) fam=gcc ;; esac
  tag="$fam"; [ "$cxx" != "clang++" ] && [ "$cxx" != "g++" ] && tag="$fam-$cxx"
  echo "== $cxx ($ver)"; record "$tag.compiler" INFO "$cxx: $ver; target: $($cxx -dumpmachine 2>/dev/null)"
  A7="$(flags_for $fam)"
  # nm for the object check: llvm-nm for clang when present, else nm
  NMC=nm; [ "$fam" = clang ] && command -v llvm-nm >/dev/null 2>&1 && NMC=llvm-nm
  # a. module objects with the real buildA7 flags (+ release variant without the debug-log define)
  if build_set "$tag.a7" "$cxx" "$A7"; then record "$tag.a7.compile" PASS "module compiles with the buildA7.sh flags"; else record "$tag.a7.compile" FAIL "module does not compile with the buildA7.sh flags (see log)"; fi
  A7R="$(echo "$A7" | sed 's/-DALPHA_DEBUG_LOG//')"
  if build_set "$tag.a7rel" "$cxx" "$A7R"; then record "$tag.a7rel.compile" PASS "module compiles with RELEASE=1 flags (no ALPHA_DEBUG_LOG)"; else record "$tag.a7rel.compile" FAIL "RELEASE=1 flags (see log)"; fi
  # b. strict warnings: reported separately so a compiler-specific WARNING does not hide as a hard failure
  if build_set "$tag.strict" "$cxx" "$A7 -Wall -Wextra -Wpedantic -Werror"; then record "$tag.strict.compile" PASS "module is clean under -Wall -Wextra -Wpedantic -Werror"; else
    if build_set "$tag.lenient" "$cxx" "$A7 -Wall -Wextra -Wpedantic"; then record "$tag.strict.compile" WARN "warnings under -Wall -Wextra -Wpedantic (see log); compiles without -Werror"; else record "$tag.strict.compile" FAIL "does not compile (see log)"; fi; fi
  # c. no exceptions / no RTTI, as an alternative host build
  if build_set "$tag.noexc" "$cxx" "$A7 -fno-exceptions -fno-rtti"; then record "$tag.noexc.compile" PASS "module compiles with -fno-exceptions -fno-rtti (buildA7.sh itself does not use them)"; else record "$tag.noexc.compile" FAIL "-fno-exceptions -fno-rtti (see log)"; fi
  [ -f "$OUT/obj/$tag.a7/GraphicsExtension.o" ] && object_independence "$tag.a7" "$NMC"
  # d. test suites (execution on this machine)
  [ -f "$OUT/obj/$tag.a7/GraphicsInstance.o" ] && run_suites "$tag.a7" "$cxx" "$A7"
  [ -f "$OUT/obj/$tag.a7/GraphicsInstance.o" ] && ui_parity "$tag.a7" "$cxx" "$A7"
  [ -f "$OUT/obj/$tag.a7/GraphicsInstance.o" ] && gl_backend "$tag.a7" "$cxx" "$A7"
  if [ "$QUICK" != 1 ]; then
    build_set "$tag.plain" "$cxx" "-std=c++17 -O1 -Wall -Wextra" && run_suites "$tag.plain" "$cxx" "-std=c++17 -O1 -Wall -Wextra" && ui_parity "$tag.plain" "$cxx" "-std=c++17 -O1 -Wall -Wextra" && gl_backend "$tag.plain" "$cxx" "-std=c++17 -O1 -Wall -Wextra"
    build_set "$tag.noexc.run" "$cxx" "-std=c++17 -O2 -fno-exceptions -fno-rtti" && run_suites "$tag.noexc.run" "$cxx" "-std=c++17 -O2 -fno-exceptions -fno-rtti"
  fi
  # e. standalone include-sandbox build + demo (strict first, lenient fallback)
  if CXX="$cxx" logcmd "standalone sandbox ($cxx, strict)" sh tools/build_gfx_standalone.sh; then record "$tag.standalone" PASS "include-sandbox build, header self-containment, demo run: all pass (-Werror)";
  elif CXX="$cxx" GFX_WERROR=0 logcmd "standalone sandbox ($cxx, lenient)" sh tools/build_gfx_standalone.sh; then record "$tag.standalone" WARN "passes only without -Werror (compiler-specific warnings, see log)";
  else record "$tag.standalone" FAIL "include-sandbox build failed (see log)"; fi
  # f. sanitizers where the compiler supports them (optional)
  if [ "${GFX_SAN:-0}" = 1 ]; then
    for san in address undefined thread; do
      if $cxx -std=c++17 -O1 -g -fsanitize=$san -Icpp tests/graphics/test_stage461_hardening.cpp $EXTSRC -o "$OUT/obj/$tag.san_$san" -pthread >> "$LOG" 2>&1; then
        res="$("$OUT/obj/$tag.san_$san" 2>&1 | tail -1)"; case "$res" in *" 0 failed"*) record "$tag.san.$san" PASS "$res" ;; *) record "$tag.san.$san" FAIL "$res" ;; esac
      else record "$tag.san.$san" SKIP "compiler/runtime does not support -fsanitize=$san here"; fi
    done
  else record "$tag.san" SKIP "sanitizers not requested (GFX_SAN=1)"; fi
  [ "$ISTERMUX" = yes ] && [ "$ARCH" = aarch64 ] && record "$tag.on-device" INFO "ran natively on Termux aarch64 (host == target): the suites above executed on ARM64 bionic"
done
[ "$HAVE_CLANG" = yes ] || record "clang" SKIP "no clang++ found on this machine: Clang compatibility is NOT VERIFIED"
[ -n "$seen" ] || record "host-compiler" FAIL "no C++ compiler found"

# ---------------------------------------------------------------- 3. Android NDK cross build (arm64-v8a)
NDK="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}"
if [ -z "$NDK" ] || [ ! -d "$NDK" ]; then
  record "ndk" SKIP "ANDROID_NDK_HOME/ANDROID_NDK_ROOT not set or not a directory: NDK cross-compile NOT VERIFIED"
else
  BIN="$(ls -d "$NDK"/toolchains/llvm/prebuilt/*/bin 2>/dev/null | head -1)"
  NCXX="$BIN/aarch64-linux-android${API}-clang++"
  if [ ! -x "$NCXX" ]; then record "ndk" FAIL "no $NCXX in the NDK (API $API)"; else
    echo "== NDK $NCXX"; record "ndk.compiler" INFO "$($NCXX --version 2>&1 | head -1)"
    A7="$(flags_for clang)"; NNM="$BIN/llvm-nm"; NRE="$BIN/llvm-readelf"
    if build_set "ndk.a7" "$NCXX" "$A7"; then record "ndk.a7.compile" PASS "module compiles for aarch64-linux-android$API with the buildA7.sh flags"; else record "ndk.a7.compile" FAIL "see log"; fi
    build_set "ndk.noexc" "$NCXX" "$A7 -fno-exceptions -fno-rtti" && record "ndk.noexc.compile" PASS "also with -fno-exceptions -fno-rtti" || record "ndk.noexc.compile" FAIL "see log"
    build_set "ndk.strict" "$NCXX" "$A7 -Wall -Wextra -Wpedantic -Werror" && record "ndk.strict.compile" PASS "clean under -Wall -Wextra -Wpedantic -Werror" || record "ndk.strict.compile" WARN "warnings or errors under strict flags (see log)"
    [ -x "$NNM" ] && object_independence "ndk.a7" "$NNM"
    if [ -f "$OUT/obj/ndk.a7/GraphicsExtension.o" ] && [ -x "$NRE" ]; then
      if "$NRE" -h "$OUT/obj/ndk.a7/GraphicsExtension.o" 2>&1 | grep -q -i 'AArch64'; then record "ndk.arch" PASS "objects are ELF AArch64"; else record "ndk.arch" FAIL "objects are not AArch64"; fi; fi
    # link the demo and the suites as Android executables
    DEMOBIN="$OUT/obj/ndk_gfx_demo"
    if "$NCXX" $A7 -static-libstdc++ -Icpp examples/gfx_host_demo/main.cpp $EXTSRC -o "$DEMOBIN" -pthread >> "$LOG" 2>&1; then
      record "ndk.demo.link" PASS "demo links as an arm64 Android executable (static libc++)"
      [ -x "$NRE" ] && { "$NRE" -d "$DEMOBIN" 2>/dev/null | grep NEEDED > "$OUT/obj/ndk_needed.txt"; record "ndk.demo.needed" INFO "DT_NEEDED: $(sed 's/.*\[\(.*\)\]/\1/' "$OUT/obj/ndk_needed.txt" | tr '\n' ' ')"; }
    else record "ndk.demo.link" FAIL "see log"; fi
    for t in $TESTS; do "$NCXX" $A7 -static-libstdc++ -Icpp "tests/graphics/$t.cpp" $EXTSRC -o "$OUT/obj/ndk_$t" -pthread >> "$LOG" 2>&1 && record "ndk.$t.link" PASS "links for arm64" || record "ndk.$t.link" FAIL "see log"; done
    # device execution only when adb sees a device
    ADB="${GFX_ADB:-adb}"
    if command -v "$ADB" >/dev/null 2>&1 && [ "$($ADB devices 2>/dev/null | awk 'NR>1 && $2=="device"' | wc -l)" -gt 0 ]; then
      $ADB push "$DEMOBIN" /data/local/tmp/gfx_demo >> "$LOG" 2>&1 && $ADB shell chmod 755 /data/local/tmp/gfx_demo >> "$LOG" 2>&1
      res="$($ADB shell /data/local/tmp/gfx_demo 2>&1 | tail -1)"; case "$res" in *"DEMO OK"*) record "device.demo" PASS "$res" ;; *) record "device.demo" FAIL "$res" ;; esac
      for t in $TESTS; do
        $ADB push "$OUT/obj/ndk_$t" /data/local/tmp/$t >> "$LOG" 2>&1; $ADB shell chmod 755 /data/local/tmp/$t >> "$LOG" 2>&1
        res="$($ADB shell /data/local/tmp/$t 2>&1 | tail -1)"; case "$res" in *" 0 failed"*) record "device.$t" PASS "$res" ;; *) record "device.$t" FAIL "$res" ;; esac
      done
    else record "device" SKIP "no adb device: execution on a device NOT VERIFIED (cross-built binaries were only linked)"; fi
  fi
fi

# ---------------------------------------------------------------- report
npass=$(awk -F'\t' '$2=="PASS"' "$RES" | wc -l | tr -d ' '); nfail=$(awk -F'\t' '$2=="FAIL"' "$RES" | wc -l | tr -d ' ')
nwarn=$(awk -F'\t' '$2=="WARN"' "$RES" | wc -l | tr -d ' '); nskip=$(awk -F'\t' '$2=="SKIP"' "$RES" | wc -l | tr -d ' ')
{
  echo "# Graphics module platform validation report"; echo
  echo '```'; cat "$OUT/env.txt"; echo "buildA7 API level: $A7API"; echo '```'; echo
  echo "Result: **$npass PASS, $nfail FAIL, $nwarn WARN, $nskip SKIP**"; echo
  echo "## NOT VERIFIED on this run"; echo
  if awk -F'\t' '$2=="SKIP"' "$RES" | grep -q .; then awk -F'\t' '$2=="SKIP"{print "- " $1 ": " $3}' "$RES"; else echo "- nothing was skipped"; fi
  echo; echo "## Results"; echo; echo "| id | status | detail |"; echo "|---|---|---|"
  awk -F'\t' '{gsub(/\|/,"/",$3); print "| " $1 " | " $2 " | " $3 " |"}' "$RES"
  echo; echo "## How to read this"; echo
  echo "- PASS lines were executed here, with the commands recorded in validation_log.txt."
  echo "- Clang, NDK and device claims exist only where the matching lines show PASS; every SKIP is unverified."
  echo "- Running on Termux aarch64 executes the module and its tests on ARM64 bionic; it does not validate the full engine build (cpp/buildA7.sh)."
} > "$OUT/validation_report.md"
echo; echo "Report: $OUT/validation_report.md   ($npass PASS, $nfail FAIL, $nwarn WARN, $nskip SKIP)"
[ "$nfail" = 0 ]
