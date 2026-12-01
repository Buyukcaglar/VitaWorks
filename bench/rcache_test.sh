#!/bin/bash
# Build and run the rcache stress test: plain -O2, then under ThreadSanitizer.
set -e
cd "$(dirname "$0")"
gcc -O2 -Wall -pthread -I../device/vwrcache rcache_test.c ../device/vwrcache/rcache.c -o /tmp/rcache_test
/tmp/rcache_test "${1:-20}"
gcc -O1 -g -Wall -pthread -fsanitize=thread -I../device/vwrcache rcache_test.c ../device/vwrcache/rcache.c -o /tmp/rcache_test_tsan
setarch "$(uname -m)" -R /tmp/rcache_test_tsan "${2:-10}" 2>&1 | tail -5
