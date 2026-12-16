#!/bin/bash
# Install usdBrain from a build tree to a scratch prefix, then configure,
# build and run cmake/consumerTest against the installed package: a C
# program through usdBrain::brain_c and a C++ program through the static
# libraries, as an engine plugin would consume them.
#
# Usage:
#   bin/test_install.sh BUILD_DIR [--rigexec PREFIX] [--config CONFIG] [--keep]
#
#   BUILD_DIR          a configured and built usdBrain build tree
#   --rigexec PREFIX   the rigExec SDK prefix, needed when BUILD_DIR was built
#                      with USDBRAIN_WITH_RIGEXEC=ON (the installed package
#                      then looks rigExec up again)
#   --config CONFIG    configuration to install from a multi-config build
#                      tree (Visual Studio); default Release there
#   --keep             leave the scratch directory in place and print it
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
usage() {
    sed -n '2,16p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//' >&2
    exit 2
}

BUILD=""
RIGEXEC=""
CONFIG=""
KEEP=0
while [ $# -gt 0 ]; do
    case "$1" in
        --rigexec) [ $# -ge 2 ] || usage; RIGEXEC="$2"; shift 2 ;;
        --config) [ $# -ge 2 ] || usage; CONFIG="$2"; shift 2 ;;
        --keep) KEEP=1; shift ;;
        -h|--help) usage ;;
        -*) echo "unknown option: $1" >&2; usage ;;
        *) [ -z "$BUILD" ] || usage; BUILD="$1"; shift ;;
    esac
done
[ -n "$BUILD" ] || usage
if [ ! -f "$BUILD/CMakeCache.txt" ]; then
    echo "error: $BUILD is not a configured build tree (no CMakeCache.txt)." >&2
    echo "  fix: bin/build.sh --build-dir $BUILD" >&2
    exit 1
fi
BUILD="$(cd "$BUILD" && pwd)"
if [ -n "$RIGEXEC" ]; then
    if [ ! -d "$RIGEXEC" ]; then
        echo "error: rigExec prefix $RIGEXEC does not exist." >&2
        exit 1
    fi
    RIGEXEC="$(cd "$RIGEXEC" && pwd)"
fi

cache() { sed -n "s/^$1:[A-Z]*=//p" "$BUILD/CMakeCache.txt" | head -n 1; }
GENERATOR="$(cache CMAKE_GENERATOR)"
BUILD_TYPE="$(cache CMAKE_BUILD_TYPE)"
WITH_RIGEXEC="$(cache USDBRAIN_WITH_RIGEXEC)"
case "$WITH_RIGEXEC" in
    ON|on|1|TRUE|true|YES|yes)
        if [ -z "$RIGEXEC" ]; then
            echo "error: $BUILD was built with USDBRAIN_WITH_RIGEXEC=ON; the consumer needs the rigExec prefix." >&2
            echo "  fix: bin/test_install.sh $BUILD --rigexec <rigExec prefix>" >&2
            exit 1
        fi ;;
esac

# What the installed package must report: the constants in the headers.
FORMAT_VERSION="$(sed -n 's/.*kBrainFormatVersion[ \t]*=[ \t]*\([0-9][0-9]*\).*/\1/p' \
    "$ROOT/libs/brainBinary/program.h" | head -n 1)"
C_API_VERSION="$(sed -n 's/^[ \t]*#[ \t]*define[ \t][ \t]*BRAIN_C_API_VERSION[ \t][ \t]*\([0-9][0-9]*\).*/\1/p' \
    "$ROOT/capi/brain_c.h" | head -n 1)"
if [ -z "$FORMAT_VERSION" ] || [ -z "$C_API_VERSION" ]; then
    echo "error: could not read kBrainFormatVersion or BRAIN_C_API_VERSION from the headers." >&2
    exit 1
fi

SCRATCH="$(mktemp -d "${TMPDIR:-/tmp}/usdBrainInstall.XXXXXX")"
cleanup() {
    if [ "$KEEP" -eq 1 ]; then
        echo "kept: $SCRATCH"
    else
        rm -rf "$SCRATCH"
    fi
}
trap cleanup EXIT
PREFIX="$SCRATCH/prefix"

config_args=()
if [ -n "$CONFIG" ]; then
    config_args=(--config "$CONFIG")
elif [ -z "$BUILD_TYPE" ]; then
    # A multi-config build tree with no --config given.
    CONFIG="Release"
    config_args=(--config "$CONFIG")
fi

echo "== install $BUILD -> $PREFIX"
cmake --install "$BUILD" --prefix "$PREFIX" "${config_args[@]+"${config_args[@]}"}" >"$SCRATCH/install.log" || {
    cat "$SCRATCH/install.log"
    echo "error: the install failed. Build the tree first: cmake --build $BUILD" >&2
    exit 1
}

missing=0
for file in include/brainBinary/program.h include/brainBinary/value.h \
            include/brainBinary/binary.h include/brainBinary/hostKinds.h \
            include/brainOps/ops.h \
            include/brainCompile/desc.h include/brainCompile/compile.h \
            include/brainCompile/hostKinds.h include/brainRuntime/runtime.h \
            include/brain_c.h lib/cmake/usdBrain/usdBrainConfig.cmake \
            lib/cmake/usdBrain/usdBrainConfigVersion.cmake \
            lib/cmake/usdBrain/usdBrainTargets.cmake; do
    if [ ! -f "$PREFIX/$file" ]; then
        echo "error: the install lacks $file" >&2
        missing=1
    fi
done
# Private headers must stay out of the installed tree.
for file in include/brainBinary/binaryInternal.h include/brainRuntime/impl.h; do
    if [ -f "$PREFIX/$file" ]; then
        echo "error: the private header $file was installed" >&2
        missing=1
    fi
done
[ "$missing" -eq 0 ] || exit 1

PREFIX_PATH="$PREFIX"
[ -z "$RIGEXEC" ] || PREFIX_PATH="$PREFIX;$RIGEXEC"

echo "== configure the consumer"
configure=(cmake -S "$ROOT/cmake/consumerTest" -B "$SCRATCH/consumer"
    "-DCMAKE_PREFIX_PATH=$PREFIX_PATH"
    "-DEXPECT_FORMAT_VERSION=$FORMAT_VERSION"
    "-DEXPECT_C_API_VERSION=$C_API_VERSION")
[ -z "$GENERATOR" ] || configure+=(-G "$GENERATOR")
# The package exports the configuration it was built in; build the consumer
# in the same one.
[ -z "$BUILD_TYPE" ] || configure+=("-DCMAKE_BUILD_TYPE=$BUILD_TYPE")
"${configure[@]}"

echo "== build the consumer"
cmake --build "$SCRATCH/consumer" "${config_args[@]+"${config_args[@]}"}"

echo "== run the consumer"
ctest_args=(--test-dir "$SCRATCH/consumer" --output-on-failure)
[ -z "$CONFIG" ] || ctest_args+=(-C "$CONFIG")
ctest "${ctest_args[@]}"

echo "install test passed: usdBrain package at .brainexec format $FORMAT_VERSION, C API $C_API_VERSION"
