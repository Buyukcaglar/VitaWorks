#pragma once
#include <stdint.h>
/* Counters for every sceIo* call made through the shim. */
typedef struct {
  uint64_t opens, open_fail, closes, reads, read_bytes, writes, write_bytes,
           seeks, seeks_moved, mkdirs, removes, getstats;
} IoStats;
extern IoStats g_io;
void io_reset(void);
