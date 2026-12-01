#!/bin/bash
# single_pass_test.sh — the installer's single-pass open (listing + unsafe-fself check together,
# VW_OPEN_INSTALL=1) must give the same verdict, listing and extracted files as the original
# two passes, and read less. Runs every VPK at hand plus deliberately corrupted copies.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
VW=$(cd "$HERE/.." && pwd)
WORK=$HOME/vw/bench; mkdir -p "$WORK/vpk"
bash "$HERE/build.sh" "$VW/VitaShell" single >/dev/null
python3 "$HERE/mkvpk.py" "$WORK/vpk" many_small mixed big_files >/dev/null
T=$WORK/single; rm -rf "$T"; mkdir -p "$T/vpk"
cp "$WORK"/vpk/*.vpk "$VW"/out/VitaShell.vpk "$VW"/out/VitaShell-baseline.vpk "$VW"/out/vwbench.vpk "$T/vpk/"
python3 "$HERE/corrupt_vpk.py" "$T/vpk/vwbench.vpk" "$T/vpk"
fail=0
for vpk in "$T"/vpk/*.vpk; do
  n=$(basename "$vpk" .vpk)
  for mode in two single; do
    R=$T/root_$mode; rm -rf "$R"; mkdir -p "$R/ux0"; cp "$vpk" "$R/ux0/t.vpk"
    if [ $mode = single ]; then export VW_OPEN_INSTALL=1; else unset VW_OPEN_INSTALL; fi
    set +e
    VW_ROOT=$R "$HERE/build/single/harness" ux0:t.vpk "$mode/$n" > "$T/$mode.jsonl" 2> "$T/$mode.err"
    echo "exit=$?" >> "$T/$mode.err"
    set -e
    (cd "$R/ux0/data/pkg" 2>/dev/null && find . -type f -print0 | sort -z | xargs -0 -r sha1sum) > "$T/$mode.files" || true
  done
  python3 - "$T" "$n" <<'EOF' || fail=1
import json, sys, re
T, n = sys.argv[1:]
def load(m):
    err = open(f"{T}/{m}.err").read()
    line = re.search(r"unsafe=.*", err)
    ph = {}
    for l in open(f"{T}/{m}.jsonl"):
        try: d = json.loads(l)
        except ValueError: continue
        ph[d["phase"]] = d
    rb = sum(ph[p]["read_bytes"] for p in ("archiveOpen", "checkUnsafeFself") if p in ph)
    return (line.group(0) if line else "-") + " " + err.strip().splitlines()[-1], open(f"{T}/{m}.files").read(), rb
(a, fa, ra), (b, fb, rb) = load("two"), load("single")
ok = a == b and fa == fb
print(f"{'OK  ' if ok else 'FAIL'} {n:<28} {b:<60} pre-extract reads {ra/1e6:6.1f} -> {rb/1e6:6.1f} MB")
if not ok:
    print("   two:   ", a, "\n   single:", b, "\n   files equal:", fa == fb)
    sys.exit(1)
EOF
done
[ $fail = 0 ] && echo "ALL OK" || { echo "SOME FAILED"; exit 1; }
