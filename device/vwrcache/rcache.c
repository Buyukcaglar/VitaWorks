/* rcache core: see rcache.h for the coherence rules. No allocation, no I/O under the lock. */
#include "rcache.h"
#include <string.h>

void rc_init(Rcache *c, uint8_t *data) {
  memset(c, 0, sizeof(*c));
  c->data = data;
}

static uint8_t *line_data(Rcache *c, uint32_t i) {
  return c->data + (uint64_t)i * RC_LINE_SECT * RC_SECT;
}

/* lines overlapping [sector, sector + nsect) -> dropped; a line being filled is left to its filler,
 * whose generation check discards it. Caller holds the lock. */
static void drop_range(Rcache *c, uint32_t sector, uint32_t nsect) {
  uint64_t lo = sector, hi = (uint64_t)sector + nsect;
  for (uint32_t i = 0; i < RC_LINES; i++) {
    RcLine *l = &c->line[i];
    if (l->state == 1 && (uint64_t)l->first < hi && (uint64_t)l->first + RC_LINE_SECT > lo)
      l->state = 0;
  }
}

int rc_read1(Rcache *c, void *ctx, uint32_t sector, void *buf) {
  uint32_t first = sector - sector % RC_LINE_SECT;
  uint32_t off = (sector - first) * RC_SECT;

  rc_lock();
  uint32_t now = rc_now_us();
  int victim = -1;
  uint32_t victim_lru = 0xFFFFFFFFu;
  for (uint32_t i = 0; i < RC_LINES; i++) {
    RcLine *l = &c->line[i];
    if (l->state == 1 && now - l->filled_us >= RC_TTL_US)
      l->state = 0;                                  /* expired */
    if (l->state == 1 && l->first == first) {        /* hit */
      /* copied under the lock, straight into the caller's buffer: no 512-byte stack copy (the
       * hooked SceSdif path runs on kernel threads with small stacks) */
      memcpy(buf, line_data(c, i) + off, RC_SECT);
      l->lru = ++c->tick;
      c->hits++;
      rc_unlock();
      return 0;
    }
    if (l->state != 2 && (l->state == 0 ? 0 : l->lru) < victim_lru) {
      victim = (int)i;
      victim_lru = l->state == 0 ? 0 : l->lru;
    }
  }
  if (victim < 0) {                                  /* every line is being filled: bypass */
    c->bypass++;
    rc_unlock();
    return rc_dev_read(ctx, sector, buf, 1);
  }
  RcLine *v = &c->line[victim];
  v->state = 2;                                      /* reserved: no one else uses this slot */
  v->first = first;
  uint32_t gen0 = c->gen;
  c->misses++;
  rc_unlock();

  int ret = rc_dev_read(ctx, first, line_data(c, (uint32_t)victim), RC_LINE_SECT);

  rc_lock();
  if (ret == 0 && c->gen == gen0) {
    v->state = 1;
    v->filled_us = rc_now_us();
    v->lru = ++c->tick;
    memcpy(buf, line_data(c, (uint32_t)victim) + off, RC_SECT);
    c->fills_kept++;
    rc_unlock();
    return 0;
  }
  v->state = 0;                                      /* failed, or a write overlapped in time */
  c->fills_dropped++;
  rc_unlock();
  /* the original request, straight from the device (line may be past the end of the card) */
  return rc_dev_read(ctx, sector, buf, 1);
}

void rc_write_begin(Rcache *c, uint32_t sector, uint32_t nsect) {
  rc_lock();
  c->gen++;
  drop_range(c, sector, nsect);
  rc_unlock();
}

void rc_write_end(Rcache *c, uint32_t sector, uint32_t nsect) {
  rc_lock();
  c->gen++;
  drop_range(c, sector, nsect);
  rc_unlock();
}

void rc_invalidate_all(Rcache *c) {
  rc_lock();
  c->gen++;
  for (uint32_t i = 0; i < RC_LINES; i++)
    if (c->line[i].state == 1) c->line[i].state = 0;
  c->invalidations++;
  rc_unlock();
}
