/*
 * rcache: small read-ahead cache for single-sector reads (VitaWorks).
 *
 * Portable core shared by the kernel module (vwrcache) and the host stress test (bench/rcache_test.c).
 * The platform supplies lock/unlock, a microsecond clock and the device read (rc_dev_read).
 *
 * Rules that keep it coherent:
 *  - Only 1-sector reads are answered from the cache. A miss reads the whole aligned line
 *    (RC_LINE_SECT sectors) in one command; anything else goes straight to the device.
 *  - Every write calls rc_write_begin() before and rc_write_end() after it reaches the device. Both
 *    bump the generation and drop overlapping lines. A line filled while the generation changed is
 *    discarded, so data read concurrently with any write is never kept.
 *  - rc_invalidate_all() for anything else that may change the card (re-init, resume, unknown calls).
 *  - Lines expire RC_TTL_US after they were filled.
 */
#ifndef RCACHE_H
#define RCACHE_H
#include <stdint.h>

#define RC_SECT       512u
#define RC_LINE_SECT  32u                      /* 16 KiB per line */
#define RC_LINES      32u                      /* 512 KiB total */
#define RC_TTL_US     2000000u

typedef struct {
  uint32_t first;     /* first sector of the line */
  uint32_t filled_us;
  uint32_t lru;
  uint8_t  state;     /* 0 empty, 1 valid, 2 filling */
} RcLine;

typedef struct {
  RcLine line[RC_LINES];
  uint8_t *data;      /* RC_LINES * RC_LINE_SECT * RC_SECT bytes */
  uint32_t gen;
  uint32_t tick;
  /* stats */
  uint32_t hits, misses, fills_kept, fills_dropped, bypass, invalidations;
} Rcache;

/* platform hooks, provided by the user of rcache.c */
void rc_lock(void);
void rc_unlock(void);
uint32_t rc_now_us(void);
/* read nsect sectors at sector into buf directly from the device; 0 on success */
int rc_dev_read(void *ctx, uint32_t sector, void *buf, uint32_t nsect);

void rc_init(Rcache *c, uint8_t *data);
/* 1-sector read through the cache. Returns the device result (0 = success). */
int rc_read1(Rcache *c, void *ctx, uint32_t sector, void *buf);
void rc_write_begin(Rcache *c, uint32_t sector, uint32_t nsect);
void rc_write_end(Rcache *c, uint32_t sector, uint32_t nsect);
void rc_invalidate_all(Rcache *c);

#endif
