#!/bin/bash
# Runs every suite, the slow ones in parts, no more than about 14 DOSBoxes at once.
# runall.sh DIR   leaves one result file for each in DIR
cd "$(dirname "$0")" || exit 1
out=${1:-../build}
PY=python
[ -n "$WIN" ] && PY="python winbox.py"         # WIN=1: the Windows program instead
go() { local n=$1; shift; "$@" > "$out/r_$n.txt" 2>&1; echo "exit $?" >> "$out/r_$n.txt"; }
for k in 0 1 2 3 4; do PART=$k/5 go host$k $PY host_suite.py & done
for k in 0 1 2; do PART=$k/3 go xfer$k $PY xfer_suite.py & done
for k in 0 1; do PART=$k/2 go mail$k $PY mail_suite.py & done
( go login $PY login_suite.py; go sc $PY sc_suite.py; WORKERS=3 go config $PY config_suite.py ) &
( WORKERS=4 go feature $PY feature_suite.py ) &
( go fm $PY fm_suite.py; go extra $PY extra_suite.py ) &
wait
grep -aE "^FAIL|[0-9]+ of [0-9]+ passed|^failures|^problems" "$out"/r_*.txt | sed 's/.*r_//' | cut -c1-200
