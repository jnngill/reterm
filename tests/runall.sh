#!/bin/bash
# Runs every suite, the slow ones in parts, no more than about 14 DOSBoxes at once.
# runall.sh DIR   leaves one result file for each in DIR
cd "$(dirname "$0")" || exit 1
out=${1:-../build}
go() { local n=$1; shift; "$@" > "$out/r_$n.txt" 2>&1; echo "exit $?" >> "$out/r_$n.txt"; }
for k in 0 1 2 3 4; do PART=$k/5 go host$k python host_suite.py & done
for k in 0 1 2; do PART=$k/3 go xfer$k python xfer_suite.py & done
for k in 0 1; do PART=$k/2 go mail$k python mail_suite.py & done
( go login python login_suite.py; go sc python sc_suite.py; WORKERS=3 go config python config_suite.py ) &
( WORKERS=4 go feature python feature_suite.py ) &
( go fm python fm_suite.py; go extra python extra_suite.py ) &
wait
grep -aE "^FAIL|[0-9]+ of [0-9]+ passed|^failures|^problems" "$out"/r_*.txt | sed 's/.*r_//' | cut -c1-200
