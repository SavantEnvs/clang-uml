#!/usr/bin/env bash
# mayhem/build.sh — clang-uml: sanitized fuzz harnesses + the upstream unit tests.
#
# 1) clang-umllib (every src/**/*.cc but main.cc) with $SANITIZER_FLAGS + DWARF 3 in
#    mayhem/build-fuzz; the harnesses link its objects using the exact link line CMake
#    generated for the clang-uml executable (main.cc.o swapped for the harness).
# 2) upstream's doctest unit tests with normal flags in mayhem/build-test (test.sh runs them).
set -euo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH

: "${SANITIZER_FLAGS=-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer}"
: "${DEBUG_FLAGS:=-g -gdwarf-3}"
: "${CC:=clang}" ; : "${CXX:=clang++}" ; : "${LIB_FUZZING_ENGINE:=-fsanitize=fuzzer}"
: "${MAYHEM_JOBS:=$(nproc)}"
: "${COVERAGE_FLAGS=}"
export CC CXX

SRC="${SRC:-/mayhem}"
cd "$SRC"
OUT="$SRC"
FUZZ_BUILD="$SRC/mayhem/build-fuzz"
TEST_BUILD="$SRC/mayhem/build-test"

COMMON_CMAKE=(-DLLVM_VERSION=19 -DCUSTOM_COMPILE_OPTIONS=-Wno-error -DGIT_VERSION=0.0.0 -DCLANG_UML_ENABLE_BACKTRACE=OFF
              -DLINK_LLVM_SHARED=ON -DCMAKE_BUILD_TYPE=)

# ---- 1) sanitized library + harnesses ------------------------------------------------------
# -fsanitize=fuzzer-no-link adds SanCov edges to the library. Upstream compiles with -Werror;
# CUSTOM_COMPILE_OPTIONS (seeded from the cache above) lands after it, so -Wno-error keeps a new
# warning under sanitizer flags from failing the build.
FUZZ_FLAGS="$SANITIZER_FLAGS $DEBUG_FLAGS -O1 -fsanitize=fuzzer-no-link"
cmake -S "$SRC" -B "$FUZZ_BUILD" "${COMMON_CMAKE[@]}" -DBUILD_TESTS=OFF \
      -DCMAKE_CXX_FLAGS="$FUZZ_FLAGS" -DCMAKE_C_FLAGS="$FUZZ_FLAGS"
cmake --build "$FUZZ_BUILD" -j"$MAYHEM_JOBS" --target clang-uml

LIBDIR="$FUZZ_BUILD/src/CMakeFiles/clang-umllib.dir"
FLAGS_MAKE="$LIBDIR/flags.make"
CXX_DEFINES=$(sed -n 's/^CXX_DEFINES = //p' "$FLAGS_MAKE")
CXX_INCLUDES=$(sed -n 's/^CXX_INCLUDES = //p' "$FLAGS_MAKE")
CXX_FLAGS=$(sed -n 's/^CXX_FLAGS = //p' "$FLAGS_MAKE" | sed 's/-Werror\b//g')
LINK_TXT="$FUZZ_BUILD/src/CMakeFiles/clang-uml.dir/link.txt"
grep -q 'CMakeFiles/clang-uml.dir/main.cc.o' "$LINK_TXT"

HOBJ="$FUZZ_BUILD/harness"
mkdir -p "$HOBJ"
$CXX $SANITIZER_FLAGS $DEBUG_FLAGS -c "$SRC/mayhem/lsan_off.cc" -o "$HOBJ/lsan_off.o"
$CC $SANITIZER_FLAGS $DEBUG_FLAGS -c "$STANDALONE_FUZZ_MAIN" -o "$HOBJ/standalone_main.o"

compile_harness() { # <src> <obj> [extra flags...]
  local src="$1" obj="$2"; shift 2
  # shellcheck disable=SC2086
  eval "$CXX $CXX_DEFINES $CXX_INCLUDES $CXX_FLAGS $* -c \"$src\" -o \"$obj\""
}
link_harness() { # <obj> <out> <engine objs/flags>
  local obj="$1" out="$2" engine="$3"
  local cmd
  # Same link line as the clang-uml executable, with the compiler called by name and main.cc.o
  # replaced by the harness.
  cmd=$(sed -e "s|^[^ ]*|$CXX|" \
            -e "s|\"CMakeFiles/clang-uml.dir/main.cc.o\"|$obj $HOBJ/lsan_off.o $engine|" \
            -e "s|-Xlinker --dependency-file=[^ ]*||" \
            -e "s|-o clang-uml |-o $out |" "$LINK_TXT")
  (cd "$FUZZ_BUILD/src" && eval "$cmd")
}
build_target() { # <name> <src> [extra flags]
  local name="$1" src="$2"; shift 2
  compile_harness "$src" "$HOBJ/$name.o" "$@"
  link_harness "$HOBJ/$name.o" "$OUT/$name" "$LIB_FUZZING_ENGINE"
  link_harness "$HOBJ/$name.o" "$OUT/$name-standalone" "$HOBJ/standalone_main.o"
}

for d in class sequence package; do
  build_target "fuzz_${d}_diagram" "$SRC/mayhem/harnesses/fuzz_diagram.cc" "-DCLANGUML_FUZZ_DIAGRAM=$d"
done
build_target fuzz_config "$SRC/mayhem/harnesses/fuzz_config.cc"
# fuzz_templates embeds upstream's tests/t00050/t00050.cc (as a raw string) so the target reads no
# file from the image.
{ printf 'R"CLANGUMLSRC('; cat "$SRC/tests/t00050/t00050.cc"; printf ')CLANGUMLSRC"\n'; } > "$HOBJ/t00050.inc"
build_target fuzz_templates "$SRC/mayhem/harnesses/fuzz_templates.cc" "-I$HOBJ"
build_target fuzz_decorators "$SRC/mayhem/harnesses/fuzz_decorators.cc"

# ---- 2) upstream unit tests, normal flags ---------------------------------------------------
cmake -S "$SRC" -B "$TEST_BUILD" "${COMMON_CMAKE[@]}" -DBUILD_TESTS=ON \
      -DCMAKE_CXX_FLAGS="-O0 $COVERAGE_FLAGS" -DCMAKE_C_FLAGS="-O0 $COVERAGE_FLAGS"
cmake --build "$TEST_BUILD" -j"$MAYHEM_JOBS" --target \
      test_decorator_parser test_util test_model test_types
