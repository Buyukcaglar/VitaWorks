/* Host stress test for device/vwrcache/rcache.c.
 *
 * Simulated card: NSECT sectors; each sector's content encodes (sector, version). The card runs
 * one command at a time (like SceSdif) and each command takes a little random time, so cache fills
 * and writes interleave in every possible order.
 * Readers check: a 1-sector read never returns a version older than the newest write that had
 * completed before the read was issued (and never a corrupt or foreign sector).
 *
 *   gcc -O2 -pthread -I../device/vwrcache rcache_test.c ../device/vwrcache/rcache.c -o rcache_test
 *   ./rcache_test [seconds]
 */
#define _GNU_SOURCE
#include "rcache.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define NSECT     8192u
#define READERS   8
#define WRITERS   4

static uint8_t card[NSECT][RC_SECT];
static _Atomic uint32_t committed[NSECT];   /* newest version whose write call has returned */
static _Atomic uint32_t next_version[NSECT];
static pthread_mutex_t card_mx = PTHREAD_MUTEX_INITIALIZER;   /* one command at a time */
static pthread_mutex_t rc_mx = PTHREAD_MUTEX_INITIALIZER;
static Rcache cache;
static uint8_t cache_data[RC_LINES * RC_LINE_SECT * RC_SECT];
static _Atomic int stop;
static _Atomic uint64_t reads, writes, errors, stale, invals;

void rc_lock(void) { pthread_mutex_lock(&rc_mx); }
void rc_unlock(void) { pthread_mutex_unlock(&rc_mx); }
uint32_t rc_now_us(void) {
  struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint32_t)(ts.tv_sec * 1000000ull + ts.tv_nsec / 1000);
}
static void jitter(unsigned *seed) { if (rand_r(seed) % 4 == 0) usleep(rand_r(seed) % 30); }

int rc_dev_read(void *ctx, uint32_t sector, void *buf, uint32_t nsect) {
  unsigned seed = (unsigned)(uintptr_t)buf ^ sector;
  jitter(&seed);                                   /* time between issue and execution */
  if ((uint64_t)sector + nsect > NSECT) return -1; /* like reading past the end of the card */
  pthread_mutex_lock(&card_mx);
  memcpy(buf, card[sector], (size_t)nsect * RC_SECT);
  pthread_mutex_unlock(&card_mx);
  jitter(&seed);
  return 0;
}

static void fill(uint8_t *p, uint32_t sector, uint32_t version) {
  for (uint32_t i = 0; i < RC_SECT / 8; i++) {
    ((uint32_t *)p)[2 * i] = sector;
    ((uint32_t *)p)[2 * i + 1] = version;
  }
}

static void do_write(uint32_t s, uint32_t n, unsigned *seed) {
  uint8_t tmp[16 * RC_SECT];
  uint32_t ver[16];
  for (uint32_t i = 0; i < n; i++) {
    ver[i] = atomic_fetch_add(&next_version[s + i], 1) + 1;
    fill(tmp + i * RC_SECT, s + i, ver[i]);
  }
  rc_write_begin(&cache, s, n);
  jitter(seed);
  pthread_mutex_lock(&card_mx);
  for (uint32_t i = 0; i < n; i++) {
    /* versions of concurrent writers to the same sector may land out of order; keep the newest */
    uint32_t cur = ((uint32_t *)card[s + i])[1];
    if (ver[i] > cur) memcpy(card[s + i], tmp + i * RC_SECT, RC_SECT);
  }
  pthread_mutex_unlock(&card_mx);
  jitter(seed);
  rc_write_end(&cache, s, n);
  for (uint32_t i = 0; i < n; i++) {               /* write call returned: now committed */
    uint32_t c = atomic_load(&committed[s + i]);
    while (ver[i] > c && !atomic_compare_exchange_weak(&committed[s + i], &c, ver[i])) {}
  }
  atomic_fetch_add(&writes, 1);
}

/* hot region near the start, so lines are shared between readers and writers */
static uint32_t pick(unsigned *seed) {
  return rand_r(seed) % 4 ? rand_r(seed) % 512 : rand_r(seed) % NSECT;
}

static void *writer(void *arg) {
  unsigned seed = (unsigned)(uintptr_t)arg * 7919u;
  while (!stop) {
    uint32_t n = rand_r(&seed) % 3 == 0 ? 1 + rand_r(&seed) % 16 : 1;
    uint32_t s = pick(&seed);
    if (s + n > NSECT) s = NSECT - n;
    do_write(s, n, &seed);
    if (rand_r(&seed) % 500 == 0) { rc_invalidate_all(&cache); atomic_fetch_add(&invals, 1); }
  }
  return NULL;
}

static void *reader(void *arg) {
  unsigned seed = (unsigned)(uintptr_t)arg * 104729u;
  uint8_t buf[RC_SECT];
  uint32_t scan = 0;
  while (!stop) {
    uint32_t s = rand_r(&seed) % 2 ? pick(&seed) : (scan++ % 1024);   /* random or folder-scan */
    if (rand_r(&seed) % 50 == 0) s = NSECT - 1 - rand_r(&seed) % 8;   /* line past card end */
    uint32_t floor = atomic_load(&committed[s]);
    if (rc_read1(&cache, NULL, s, buf) != 0) { atomic_fetch_add(&errors, 1); continue; }
    uint32_t got_s = ((uint32_t *)buf)[0], got_v = ((uint32_t *)buf)[1];
    int ok = got_s == s || (got_s == 0 && got_v == 0 && floor == 0);  /* never-written sector */
    for (uint32_t i = 1; ok && i < RC_SECT / 8; i++)
      ok = ((uint32_t *)buf)[2 * i] == got_s && ((uint32_t *)buf)[2 * i + 1] == got_v;
    if (!ok) { atomic_fetch_add(&errors, 1); fprintf(stderr, "CORRUPT sector %u\n", s); }
    else if (got_v < floor) {
      atomic_fetch_add(&stale, 1);
      fprintf(stderr, "STALE sector %u: got v%u, v%u was committed before the read\n", s, got_v, floor);
    }
    atomic_fetch_add(&reads, 1);
  }
  return NULL;
}

int main(int argc, char **argv) {
  int secs = argc > 1 ? atoi(argv[1]) : 10;
  rc_init(&cache, cache_data);
  pthread_t t[READERS + WRITERS];
  for (int i = 0; i < READERS; i++) pthread_create(&t[i], NULL, reader, (void *)(uintptr_t)(i + 1));
  for (int i = 0; i < WRITERS; i++) pthread_create(&t[READERS + i], NULL, writer, (void *)(uintptr_t)(i + 100));
  sleep(secs);
  stop = 1;
  for (int i = 0; i < READERS + WRITERS; i++) pthread_join(t[i], NULL);
  printf("reads %llu writes %llu invalidate_all %llu | hits %u misses %u fills kept %u dropped %u bypass %u\n",
         (unsigned long long)reads, (unsigned long long)writes, (unsigned long long)invals,
         cache.hits, cache.misses, cache.fills_kept, cache.fills_dropped, cache.bypass);
  printf("errors %llu STALE %llu -> %s\n", (unsigned long long)errors, (unsigned long long)stale,
         errors || stale ? "FAIL" : "PASS");
  return errors || stale ? 1 : 0;
}
