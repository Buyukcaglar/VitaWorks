#!/bin/bash
# ThreadSanitizer run of the fixed variant: full extract under the card-latency model, plus cancel and write-error paths.
set -e
HERE=$(cd "$(dirname "$0")" && pwd); VW=$(cd "$HERE/.." && pwd)
SAN=thread bash "$HERE/build.sh" "$VW/VitaShell" fixed-tsan >/dev/null
for env in "VW_IO_MODEL=0.02" "VW_IO_MODEL=0.02 VW_CANCEL_AT=4000000" "VW_FAIL_WRITE_AT=700" ""; do
  R=~/vw/bench/tsan; rm -rf $R; mkdir -p $R/ux0; cp ~/vw/bench/vpk/many_small.vpk $R/ux0/t.vpk
  setarch "$(uname -m)" -R env VW_ROOT=$R $env TSAN_OPTIONS="halt_on_error=1" "$HERE/build/fixed-tsan/harness" ux0:t.vpk tsan > /dev/null 2> $R.err || true
  echo "[$env] $(grep -c 'WARNING: ThreadSanitizer' $R.err) tsan warnings; $(grep -o 'extract result=[-0-9]*' $R.err)"
done
