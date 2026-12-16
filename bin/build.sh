#!/bin/bash
# Configure, build and test usdBrain in one step.
#
# Usage:
#   bin/build.sh [--build-dir DIR] [--rigexec PREFIX] [--usd PREFIX]
#                [--build-type TYPE] [--sanitize LIST] [--jobs N] [--no-tests]
#                [--install-test] [-- extra cmake configure arguments]
#
#   --build-dir DIR    build tree (default: build, or build-norig without
#                      --rigexec)
#   --rigexec PREFIX   the rigExec SDK prefix: an install of usdRig's USD-free
#                      configuration (see README.md). With it brainRig is
#                      built (USDBRAIN_WITH_RIGEXEC=ON); without it the build
#                      is configured with USDBRAIN_WITH_RIGEXEC=OFF.
#   --usd PREFIX       an OpenUSD install (the directory holding
#                      pxrConfig.cmake): builds brainLoader and brainc
#                      (USDBRAIN_WITH_USD=ON). Default build dir build-usd.
#   --build-type TYPE  CMAKE_BUILD_TYPE (default: RelWithDebInfo)
#   --sanitize LIST    build with sanitizers, e.g. address,undefined
#   --jobs N           parallel build and test jobs (default: the core count)
#   --no-tests         build only
#   --install-test     also run bin/test_install.sh on the result
#
# The environment variables RIGEXEC_PREFIX and USD_PREFIX are used when
# --rigexec and --usd are not given.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
usage() {
    sed -n '2,25p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//' >&2
    exit 2
}

BUILD=""
RIGEXEC="${RIGEXEC_PREFIX:-}"
USD="${USD_PREFIX:-}"
BUILD_TYPE="RelWithDebInfo"
SANITIZE=""
JOBS=""
TESTS=1
INSTALL_TEST=0
extra=()
while [ $# -gt 0 ]; do
    case "$1" in
        --build-dir) [ $# -ge 2 ] || usage; BUILD="$2"; shift 2 ;;
        --rigexec) [ $# -ge 2 ] || usage; RIGEXEC="$2"; shift 2 ;;
        --usd) [ $# -ge 2 ] || usage; USD="$2"; shift 2 ;;
        --build-type) [ $# -ge 2 ] || usage; BUILD_TYPE="$2"; shift 2 ;;
        --sanitize) [ $# -ge 2 ] || usage; SANITIZE="$2"; shift 2 ;;
        --jobs) [ $# -ge 2 ] || usage; JOBS="$2"; shift 2 ;;
        --no-tests) TESTS=0; shift ;;
        --install-test) INSTALL_TEST=1; shift ;;
        -h|--help) usage ;;
        --) shift; extra=("$@"); break ;;
        *) echo "unknown argument: $1" >&2; usage ;;
    esac
done

if [ -z "$JOBS" ]; then
    JOBS="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)"
fi

args=(-S "$ROOT" "-DCMAKE_BUILD_TYPE=$BUILD_TYPE")
prefixes=()
if [ -n "$USD" ]; then
    if [ ! -f "$USD/pxrConfig.cmake" ]; then
        echo "error: $USD is not an OpenUSD install (no pxrConfig.cmake)." >&2
        echo "  fix: pass the directory OpenUSD was installed to, or drop --usd." >&2
        exit 1
    fi
    USD="$(cd "$USD" && pwd)"
    BUILD="${BUILD:-$ROOT/build-usd}"
    args+=(-DUSDBRAIN_WITH_USD=ON "-Dpxr_DIR=$USD")
    prefixes+=("$USD")
fi
if [ -n "$RIGEXEC" ]; then
    if [ ! -f "$RIGEXEC/lib/cmake/rigExec/rigExecConfig.cmake" ]; then
        echo "error: $RIGEXEC is not a rigExec SDK prefix (no lib/cmake/rigExec/rigExecConfig.cmake)." >&2
        echo "  fix: build and install usdRig's USD-free configuration there (README.md," >&2
        echo "       \"Build with rigExec\"), or drop --rigexec to build without brainRig." >&2
        exit 1
    fi
    RIGEXEC="$(cd "$RIGEXEC" && pwd)"
    BUILD="${BUILD:-$ROOT/build}"
    args+=(-DUSDBRAIN_WITH_RIGEXEC=ON)
    prefixes+=("$RIGEXEC")
else
    BUILD="${BUILD:-$ROOT/build-norig}"
    args+=(-DUSDBRAIN_WITH_RIGEXEC=OFF)
fi
if [ ${#prefixes[@]} -gt 0 ]; then
    joined="$(IFS=';'; echo "${prefixes[*]}")"
    args+=("-DCMAKE_PREFIX_PATH=$joined")
fi
[ -z "$SANITIZE" ] || args+=("-DUSDBRAIN_SANITIZE=$SANITIZE")
# Ninja when it is there and the tree is new; an existing tree keeps the
# generator it was made with.
if [ ! -f "$BUILD/CMakeCache.txt" ] && command -v ninja >/dev/null 2>&1; then
    args+=(-G Ninja)
fi

echo "== configure $BUILD"
cmake -B "$BUILD" "${args[@]}" "${extra[@]+"${extra[@]}"}"
echo "== build"
cmake --build "$BUILD" --parallel "$JOBS"
if [ "$TESTS" -eq 1 ]; then
    echo "== test"
    ctest --test-dir "$BUILD" --output-on-failure --parallel "$JOBS"
fi
if [ "$INSTALL_TEST" -eq 1 ]; then
    if [ -n "$RIGEXEC" ]; then
        "$ROOT/bin/test_install.sh" "$BUILD" --rigexec "$RIGEXEC"
    else
        "$ROOT/bin/test_install.sh" "$BUILD"
    fi
fi
echo "ok: $BUILD"
