#!/usr/bin/env bash
# Builds and runs everything the Unity package can check without Unity:
#   1. the native library staged from the usdBrain prefix (native~/: brain_rig_c
#      and rigExec's two shared libraries), the fixture writer with its C++
#      reference run, and the C reference run; the two references must be
#      byte-identical;
#   2. check_bindings.py: every function of brain_c.h and brain_rig_c.h is bound;
#   3. the engine-independent assembly (Runtime/Interop, as is) and the console
#      test suite against the native library;
#   4. the stub compile of the Unity-dependent assemblies, with and without the
#      optional Input System and Burst defines.
#
#   run.sh --prefix <usdbrain-prefix> --rigexec <rigexec-prefix> \
#          --source <usdBrain source tree of that prefix> --build <scratch dir>
#
# Needs CMake, a C/C++ compiler, Python 3 and a .NET 8 SDK; no NuGet access.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
prefix="" rigexec="" source="" build=""
while [ $# -gt 0 ]; do
    case "$1" in
        --prefix) prefix="$2"; shift 2 ;;
        --rigexec) rigexec="$2"; shift 2 ;;
        --source) source="$2"; shift 2 ;;
        --build) build="$2"; shift 2 ;;
        *) echo "unknown argument $1"; exit 2 ;;
    esac
done
if [ -z "$prefix" ] || [ -z "$rigexec" ] || [ -z "$source" ] || [ -z "$build" ]; then
    sed -n '2,13p' "$0"
    exit 2
fi
mkdir -p "$build"
build="$(cd "$build" && pwd)"
native="$build/native"
fixtures="$native/fixtures"

echo "== native library, fixtures and references"
cmake -S "$here/native" -B "$native" -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH="$prefix;$rigexec" -DUSDBRAIN_SOURCE_DIR="$source" >/dev/null
cmake --build "$native" -j2
mkdir -p "$fixtures"
"$native/brainUnityFixtures" "$source/libs/brainRig/tests/fixtures/tutorial_rolling_ball.rigexec" "$fixtures"
"$native/brainUnityReference" "$fixtures/ball.rigexec" "$fixtures/ball.brainexec" "$fixtures/reference_c.txt"
cmp "$fixtures/reference_c.txt" "$fixtures/reference_cpp.txt"
echo "the C and C++ references are byte-identical"

echo "== bindings"
python3 "$here/check_bindings.py" "$prefix/include/brain_c.h" "$prefix/include/brain_rig_c.h"

echo "== engine-independent assembly and its tests"
export USDBRAIN_UNITY_DOTNET_OUT="$build/dotnet"
export DOTNET_CLI_TELEMETRY_OPTOUT=1
dotnet build "$here/Tests/UsdBrain.Standalone.Tests.csproj" -c Release
dotnet "$USDBRAIN_UNITY_DOTNET_OUT/bin/UsdBrain.Standalone.Tests/Release/net8.0/UsdBrain.Standalone.Tests.dll" \
    --native "$native/usdbrain_unity/lib" --fixtures "$fixtures"

echo "== stub compile of the Unity-dependent assemblies (not a Unity compile)"
for defines in "" "USDBRAIN_INPUT_SYSTEM%3BUSDBRAIN_BURST"; do
    dotnet build "$here/StubCompile/UsdBrain.Tests.Editor.csproj" -c Release "-p:StubDefines=$defines"
    dotnet build "$here/StubCompile/UsdBrain.Tests.Runtime.csproj" -c Release "-p:StubDefines=$defines"
done
echo "all standalone checks passed"
