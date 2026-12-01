#!/bin/bash
# Build both harness variants (if needed) and run the differential edge-case tests.
set -e
HERE=$(cd "$(dirname "$0")" && pwd); VW=$(cd "$HERE/.." && pwd)
bash "$HERE/build.sh" "$VW/upstream/VitaShell" baseline >/dev/null
bash "$HERE/build.sh" "$VW/VitaShell" fixed >/dev/null
[ -f ~/vw/bench/vpk/many_small.vpk ] || python3 "$HERE/mkvpk.py" ~/vw/bench/vpk many_small
python3 "$HERE/edge_test.py"
