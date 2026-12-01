#!/bin/bash
# build_vitashell.sh [src_dir] [out_name] — cross-compile a VitaShell tree to a VPK with VitaSDK.
# Default: the working fork at VitaWorks/VitaShell -> VitaWorks/out/VitaShell.vpk
# TITLEID=XXXXYYYYY [APPNAME="..."]: build under another title ID so it installs next to stock VitaShell
#   (a running VitaShell cannot promote a VPK that replaces itself: error 0x80101114)
# AUTHOR="by ...": replace the "by TheFloW" line on the LiveArea card
# PERF=1: also apply patches/perf-log.patch and build with -DPERF_LOG=ON (phase timings in ux0:data/VitaShell/perf.log)
set -e
export VITASDK=$HOME/vitasdk; export PATH=$VITASDK/bin:$PATH
VW=$(cd "$(dirname "$0")/.." && pwd)
SRC=${1:-$VW/VitaShell}; NAME=${2:-VitaShell}
W=$HOME/vw/build/$NAME; mkdir -p "$W" "$VW/out"
rsync -a --delete --exclude .git --exclude build "$SRC"/ "$W/src/"
if [ "$PERF" = 1 ]; then
  (cd "$W/src" && sed -i 's/\r$//' CMakeLists.txt package_installer.c archive.c && patch -p1 -s < "$VW/patches/perf-log.patch")
  CMAKE_EXTRA="$CMAKE_EXTRA -DPERF_LOG=ON"
fi
if [ -n "$TITLEID" ]; then
  sed -i 's/\r$//; s/^set(VITA_TITLEID .*/set(VITA_TITLEID  "'"$TITLEID"'")/; s/^set(VITA_APP_NAME .*/set(VITA_APP_NAME "'"${APPNAME:-VitaShell $TITLEID}"'")/' "$W/src/CMakeLists.txt"
  grep -E "^set\(VITA_(TITLEID|APP_NAME)" "$W/src/CMakeLists.txt"
fi
if [ -n "$AUTHOR" ]; then  # AUTHOR="by ...": the author line on the LiveArea card
  sed -i 's/\r$//; s|>by TheFloW</str>|>'"$AUTHOR"'</str>|' "$W/src/pkg/sce_sys/livearea/contents/template.xml"
  grep -F "$AUTHOR" "$W/src/pkg/sce_sys/livearea/contents/template.xml"
fi
mkdir -p "$W/src/build" && cd "$W/src/build"
cmake .. -DCMAKE_BUILD_TYPE=Release $CMAKE_EXTRA > cmake.log 2>&1
make -j"$(nproc)" 2>&1 | grep -E "error|warning: implicit|VitaShell.vpk" || true
test -f VitaShell.vpk
cp VitaShell.vpk "$VW/out/$NAME.vpk"
ls -la "$VW/out/$NAME.vpk"
