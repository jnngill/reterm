#!/bin/bash
# Run DOS commands in DOSBox-X with build/ mounted as C:. Usage: rundos.sh CMD...
# Extra dosbox-x arguments can be passed in the DOSBOX_ARGS variable.
HERE=$(cd "$(dirname "$0")" && pwd -W)
cmd=(dosbox-x -silent -fastlaunch -nomenu -exit $DOSBOX_ARGS -c "mount c $HERE/build" -c "c:")
for c in "$@"; do cmd+=(-c "$c"); done
timeout "${DOS_TIMEOUT:-60}" "${cmd[@]}" >/dev/null 2>&1
