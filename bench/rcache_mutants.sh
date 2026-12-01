#!/bin/bash
# Prove the stress test has teeth: each deliberately broken copy of rcache.c must FAIL.
cd "$(dirname "$0")"
M=/tmp/rc_mut; rm -rf $M; mkdir -p $M
cp ../device/vwrcache/rcache.h $M/
sed 's/if (ret == 0 \&\& c->gen == gen0) {/if (ret == 0) {/' ../device/vwrcache/rcache.c > $M/no_gen.c
sed 's/^  drop_range(c, sector, nsect);$/  (void)drop_range;/' ../device/vwrcache/rcache.c > $M/no_drop.c
for m in no_gen no_drop; do
  grep -c "c->gen == gen0\|^  drop_range(c, sector, nsect);" $M/$m.c | sed "s/^/$m remaining guarded lines: /"
  gcc -O2 -pthread -I$M rcache_test.c $M/$m.c -o $M/$m 2>/dev/null && $M/$m 8 2>/dev/null | tail -1 | sed "s/^/$m: /"
done
echo "tsan warnings in a clean run:"
gcc -O1 -g -pthread -fsanitize=thread -I../device/vwrcache rcache_test.c ../device/vwrcache/rcache.c -o $M/tsan
setarch "$(uname -m)" -R $M/tsan 8 2>&1 | grep -c "WARNING: ThreadSanitizer"
