#!/bin/bash
# Build device/vwbench -> out/vwbench.vpk (base for device test VPKs + I/O benchmark app)
set -e
export VITASDK=$HOME/vitasdk; export PATH=$VITASDK/bin:$PATH
VW=$(cd "$(dirname "$0")/.." && pwd)
T=$HOME/vw/build/vwtrace; rm -rf "$T"; mkdir -p "$T"
(cd "$T" && cmake "$VW/device/vwtrace" > cmake.log && make 2>&1 | grep -E "error|warning" || true)
test -f "$T/vwtrace.skprx"
D=$HOME/vw/build/vwdump; rm -rf "$D"; mkdir -p "$D"
(cd "$D" && cmake "$VW/device/vwdump" > cmake.log && make 2>&1 | grep -E "error|warning" || true)
test -f "$D/vwdump.skprx"
M=$HOME/vw/build/vwmkdir; rm -rf "$M"; mkdir -p "$M"
(cd "$M" && cmake "$VW/vwmkdir" > cmake.log && make 2>&1 | grep -E "error|warning" || true)
test -f "$M/vwmkdir.skprx"
R=$HOME/vw/build/vwrcache; rm -rf "$R"; mkdir -p "$R"
(cd "$R" && cmake "$VW/device/vwrcache" > cmake.log && make 2>&1 | grep -E "error|warning" || true)
test -f "$R/vwrcache.skprx"
W=$HOME/vw/build/vwbench; rm -rf "$W"; mkdir -p "$W" "$VW/out"
cd "$W" && cmake "$VW/device/vwbench" -DVWTRACE_SKPRX="$T/vwtrace.skprx" -DVWDUMP_SKPRX="$D/vwdump.skprx" -DVWMKDIR_SKPRX="$M/vwmkdir.skprx" -DVWRCACHE_SKPRX="$R/vwrcache.skprx" > cmake.log && make 2>&1 | grep -E "error|warning" || true
cp vwbench.vpk "$VW/out/vwbench.vpk" && ls -la "$VW/out/vwbench.vpk"
