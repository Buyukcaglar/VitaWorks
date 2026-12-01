#!/bin/bash
# build.sh <VitaShell source tree> <variant name>
# Compiles that tree's real archive.c against the host shim into bench/build/<variant>/harness
set -e
SRC=$1; VAR=$2
HERE=$(cd "$(dirname "$0")" && pwd)
LA=$HOME/vw/libarchive
B=$HERE/build/$VAR; rm -rf "$B"; mkdir -p "$B"
cp "$SRC"/archive.c "$SRC"/archive.h "$SRC"/file.h "$SRC"/elf.h "$SRC"/vitashell_error.h "$B"/
cp "$HERE"/shim/*.h "$HERE"/shim/*.c "$HERE"/harness.c "$B"/
cd "$B"
gcc ${SAN:+-fsanitize=$SAN} -O2 -g -std=gnu11 -w -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -iquote . -I$LA/include -o harness harness.c archive.c sce_shim.c $LA/lib/libarchive.a -lz -lpthread
echo "built $B/harness"
