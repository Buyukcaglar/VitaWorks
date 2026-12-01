#!/bin/bash
# run_bench.sh [profiles...]  — build harness for baseline + fixed VitaShell, run each VPK profile, verify output.
# Results: bench/results/results.jsonl (one JSON object per phase) and progress traces.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
VW=$(cd "$HERE/.." && pwd)
WORK=$HOME/vw/bench; mkdir -p "$WORK/vpk" "$HERE/results"
PROFILES=${*:-many_small mixed big_files}
bash "$HERE/build.sh" "$VW/upstream/VitaShell" baseline >/dev/null
bash "$HERE/build.sh" "$VW/VitaShell" fixed >/dev/null
python3 "$HERE/mkvpk.py" "$WORK/vpk" $PROFILES
OUT=$HERE/results/results.jsonl; : > "$OUT"
for p in $PROFILES; do
  for v in baseline fixed; do
    R=$WORK/root_$v; rm -rf "$R"; mkdir -p "$R/ux0"
    cp "$WORK/vpk/$p.vpk" "$R/ux0/"
    VW_ROOT=$R "$HERE/build/$v/harness" "ux0:$p.vpk" "$v/$p" "$HERE/results/trace_${v}_$p.txt" >> "$OUT"
    python3 "$HERE/verify.py" "$WORK/vpk/$p.vpk" "$R/ux0/data/pkg" | sed "s/^/[$v] /"
  done
done
python3 "$HERE/report.py" "$OUT"
