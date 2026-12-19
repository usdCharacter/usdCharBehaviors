#!/bin/bash
# Opens the host-free town NPC (examples/usdview) in usdview, with the
# brain ticking under Hydra through brainImaging and the biped drawn by
# rigExec's imaging chain.
#
# Usage:
#   bin/usdview_town.sh <usdRig>/examples/biped/Biped.usda [usdview args...]
#
# Environment:
#   USDBRAIN_PREFIX  this repository's install (default: install), built
#                    with USDBRAIN_WITH_USD=ON and USDBRAIN_WITH_RIGEXEC_USD=ON
#   RIGEXEC_PREFIX   usdRig's install, built with OpenUSD and imaging
#   SECONDS_TO_RUN   length of the timeline (default: 80, one day's round)
#   USDVIEW          the usdview to run (default: usdview on PATH)
#
# The root layer it composes is written to a temporary directory: the
# brain over (town_npc_usdview.usda), the biped and the town props
# (town_set.usda), on a 24 fps timeline. The brain ticks 60 times a second
# of stage time; play forward from the first frame.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if [ $# -lt 1 ]; then
    sed -n '2,20p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//' >&2
    exit 2
fi
BIPED="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
shift
[ -f "$BIPED" ] || { echo "no such file: $BIPED" >&2; exit 1; }

BRAIN_PREFIX="${USDBRAIN_PREFIX:-$ROOT/install}"
RIG_PREFIX="${RIGEXEC_PREFIX:?set RIGEXEC_PREFIX to the usdRig install}"
SECS="${SECONDS_TO_RUN:-80}"
FPS=24
END=$((SECS * FPS))

for dir in "$BRAIN_PREFIX/plugin/brainImaging/resources" \
           "$BRAIN_PREFIX/plugin/usdBrain/resources" \
           "$RIG_PREFIX/lib/usd/rigExecSchema/resources" \
           "$RIG_PREFIX/lib/usd/rigExecImaging/resources"; do
    [ -f "$dir/plugInfo.json" ] || { echo "no plugInfo.json in $dir" >&2; exit 1; }
    PXR_PLUGINPATH_NAME="$dir${PXR_PLUGINPATH_NAME:+:$PXR_PLUGINPATH_NAME}"
done
export PXR_PLUGINPATH_NAME

WORK="$(mktemp -d "${TMPDIR:-/tmp}/usdview_town.XXXXXX")"
EX="$ROOT/examples/usdview"
cat > "$WORK/town.usda" <<USDA
#usda 1.0
(
    defaultPrim = "Biped"
    metersPerUnit = 0.01
    upAxis = "Y"
    startTimeCode = 0
    endTimeCode = $END
    framesPerSecond = $FPS
    timeCodesPerSecond = $FPS
    subLayers = [
        @$EX/town_npc_usdview.usda@,
        @$BIPED@,
        @$EX/town_set.usda@
    ]
)
USDA
echo "usdview_town: $WORK/town.usda" >&2
exec "${USDVIEW:-usdview}" "$WORK/town.usda" "$@"
