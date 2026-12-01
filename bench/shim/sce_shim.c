/* POSIX implementation of the subset of sceIo* + VitaShell helpers that the
 * I/O code under test needs. Every call is counted in g_io.
 * "ux0:" etc. are mapped to $VW_ROOT/<device>/ . */
#define _GNU_SOURCE
#include "main.h"
#include "utils.h"
#include "psarc.h"
#include "iostats.h"
#include <fcntl.h>
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>

IoStats g_io;
#define CNT(f, n) __atomic_fetch_add(&g_io.f, (n), __ATOMIC_RELAXED)

/* VW_IO_MODEL=<scale>: sleep like the real SD2Vita card measured by vwbench
 * (create 37 ms, mkdir 37 ms, write 15 MiB/s, read 19 MiB/s), times <scale>, so that
 * the writer thread is exercised against realistic blocking with a full queue.
 * VW_FAIL_WRITE_AT=<n>: the n-th sceIoWrite fails (error-path testing). */
static double io_scale = -1; static long fail_write_at = -1, write_no;
static void model_init(void) {
  if (io_scale >= 0) return;
  io_scale = getenv("VW_IO_MODEL") ? atof(getenv("VW_IO_MODEL")) : 0;
  fail_write_at = getenv("VW_FAIL_WRITE_AT") ? atol(getenv("VW_FAIL_WRITE_AT")) : -1;
}
static void model_sleep(double sec) { model_init(); if (io_scale > 0) usleep((useconds_t)(sec * io_scale * 1e6)); }
void io_reset(void) { memset(&g_io, 0, sizeof(g_io)); }

static void map_path(const char *in, char *out, size_t n) {
  const char *root = getenv("VW_ROOT"); if (!root) root = ".";
  const char *c = strchr(in, ':');
  if (c) snprintf(out, n, "%s/%.*s/%s", root, (int)(c - in), in, c + 1);
  else   snprintf(out, n, "%s", in);
}
static int sce_err(void) { return (int)(0x80010000u | (unsigned)errno); }

SceUID sceIoOpen(const char *file, int flags, SceMode mode) {
  char p[2048]; map_path(file, p, sizeof(p));
  int f = 0;
  if ((flags & 3) == SCE_O_RDONLY) f = O_RDONLY; else if ((flags & 3) == SCE_O_WRONLY) f = O_WRONLY; else f = O_RDWR;
  if (flags & SCE_O_CREAT) f |= O_CREAT;
  if (flags & SCE_O_TRUNC) f |= O_TRUNC;
  if (flags & SCE_O_APPEND) f |= O_APPEND;
  CNT(opens, 1);
  if (flags & SCE_O_CREAT) model_sleep(0.037);
  int fd = open(p, f, 0777);
  if (fd < 0) { CNT(open_fail, 1); return sce_err(); }
  return fd;
}
int sceIoClose(SceUID fd) { CNT(closes, 1); return close(fd); }
int sceIoRead(SceUID fd, void *d, SceSize s) {
  CNT(reads, 1); ssize_t r = read(fd, d, s); if (r > 0) { CNT(read_bytes, r); model_sleep(r / (19.0 * 1048576)); }
  return r < 0 ? sce_err() : (int)r;
}
int sceIoWrite(SceUID fd, const void *d, SceSize s) {
  model_init();
  if (__atomic_add_fetch(&write_no, 1, __ATOMIC_RELAXED) == fail_write_at) return (int)0x8001001C; /* ENOSPC */
  CNT(writes, 1); ssize_t r = write(fd, d, s); if (r > 0) { CNT(write_bytes, r); model_sleep(r / (15.0 * 1048576)); }
  return r < 0 ? sce_err() : (int)r;
}
SceOff sceIoLseek(SceUID fd, SceOff off, int wh) {
  CNT(seeks, 1);
  off_t before = lseek(fd, 0, SEEK_CUR);
  off_t r = lseek(fd, off, wh == SCE_SEEK_SET ? SEEK_SET : wh == SCE_SEEK_CUR ? SEEK_CUR : SEEK_END);
  if (r != before) CNT(seeks_moved, 1);
  return r < 0 ? sce_err() : r;
}
int sceIoMkdir(const char *dir, SceMode m) {
  char p[2048]; map_path(dir, p, sizeof(p)); CNT(mkdirs, 1); model_sleep(0.037);
  if (mkdir(p, 0777) < 0) return errno == EEXIST ? (int)SCE_ERROR_ERRNO_EEXIST : sce_err();
  return 0;
}
int sceIoRemove(const char *file) { char p[2048]; map_path(file, p, sizeof(p)); CNT(removes, 1); return unlink(p); }
int sceIoGetstat(const char *file, SceIoStat *st) {
  char p[2048]; map_path(file, p, sizeof(p)); CNT(getstats, 1);
  struct stat s; if (stat(p, &s) < 0) return sce_err();
  memset(st, 0, sizeof(*st));
  st->st_mode = S_ISDIR(s.st_mode) ? SCE_S_IFDIR : SCE_S_IFREG; st->st_size = s.st_size; return 0;
}
void sceRtcSetTime_t(SceDateTime *t, time_t v) { memset(t, 0, sizeof(*t)); (void)v; }
void convertLocalTimeToUtc(SceDateTime *o, SceDateTime *i) { *o = *i; }

/* --- file.c / utils.c helpers (simplified, same semantics for unsorted lists) --- */
int ReadFile(const char *file, void *buf, int size) {
  SceUID fd = sceIoOpen(file, SCE_O_RDONLY, 0); if (fd < 0) return fd;
  int r = sceIoRead(fd, buf, size); sceIoClose(fd); return r;
}
int checkFileExist(const char *file) { SceUID fd = sceIoOpen(file, SCE_O_RDONLY, 0); if (fd < 0) return 0; sceIoClose(fd); return 1; }
int getFileType(const char *file) { (void)file; return FILE_TYPE_UNKNOWN; }
void fileListAddEntry(FileList *l, FileListEntry *e, int sort) {
  (void)sort; e->next = NULL; e->previous = l->tail;
  if (!l->head) l->head = e; else l->tail->next = e;
  l->tail = e; l->length++;
}
void fileListEmpty(FileList *l) {
  FileListEntry *e = l->head;
  while (e) { FileListEntry *n = e->next; free(e->name); free(e); e = n; }
  l->head = l->tail = NULL; l->length = l->files = l->folders = 0;
}
int hasEndSlash(const char *p) { size_t n = strlen(p); return n && p[n - 1] == '/'; }
int removeEndSlash(char *p) { size_t n = strlen(p); if (n && p[n - 1] == '/') { p[n - 1] = 0; return 1; } return 0; }
int addEndSlash(char *p) { size_t n = strlen(p); if (n && p[n - 1] != '/') { p[n] = '/'; p[n + 1] = 0; return 1; } return 0; }

/* --- elf.c: harness VPKs carry plain (non-SCE) eboots, so these are never reached --- */
#include "elf.h"
int checkForUnsafeImports(const Elf32_Ehdr *e, const Elf32_Phdr *p, void *b) { (void)e; (void)p; (void)b; return 0; }
char *uncompressBuffer(const Elf32_Ehdr *e, const Elf32_Phdr *p, const segment_info *s, const char *b) { (void)e; (void)p; (void)s; (void)b; return NULL; }

/* --- psarc stubs --- */
int fileListGetPsarcEntries(FileList *l, const char *p, int s) { return -1; }
int getPsarcPathInfo(const char *p, uint64_t *a, uint32_t *b, uint32_t *c, int (*h)(const char *)) { return -1; }
int extractPsarcPath(const char *s, const char *d, FileProcessParam *p) { return -1; }
int psarcFileGetstat(const char *f, SceIoStat *s) { return -1; }
int psarcFileOpen(const char *f, int fl, SceMode m) { return -1; }
int psarcFileRead(SceUID fd, void *d, SceSize s) { return -1; }
int psarcFileClose(SceUID fd) { return -1; }
int psarcClose(void) { return -1; }
int psarcOpen(const char *f) { return -1; }

/* --- threads / semaphores --- */
#define MAX_OBJ 64
typedef struct { SceKernelThreadEntry entry; pthread_t t; void *args; SceSize len; int used, started; } ShimThread;
static ShimThread threads[MAX_OBJ];
static sem_t *semas[MAX_OBJ];
static pthread_mutex_t obj_lock = PTHREAD_MUTEX_INITIALIZER;
static void *thread_tramp(void *a) { ShimThread *t = a; t->entry(t->len, t->args); return NULL; }
SceUID sceKernelCreateThread(const char *n, SceKernelThreadEntry e, int pr, int st, SceUInt at, int cpu, const void *o) {
  pthread_mutex_lock(&obj_lock);
  for (int i = 0; i < MAX_OBJ; i++) if (!threads[i].used) { memset(&threads[i], 0, sizeof(threads[i])); threads[i].used = 1; threads[i].entry = e; pthread_mutex_unlock(&obj_lock); return 0x40000 + i; }
  pthread_mutex_unlock(&obj_lock); return -1;
}
int sceKernelStartThread(SceUID id, SceSize len, void *argp) {
  ShimThread *t = &threads[id - 0x40000];
  t->args = malloc(len ? len : 1); memcpy(t->args, argp, len); t->len = len;   /* args are copied, like on the Vita */
  t->started = 1; return pthread_create(&t->t, NULL, thread_tramp, t) ? -1 : 0;
}
int sceKernelWaitThreadEnd(SceUID id, int *stat, SceUInt *to) {
  ShimThread *t = &threads[id - 0x40000]; if (t->started) pthread_join(t->t, NULL);
  free(t->args); t->used = 0; return 0;
}
int sceKernelDeleteThread(SceUID id) { threads[id - 0x40000].used = 0; return 0; }
int sceKernelExitDeleteThread(int status) { return status; }  /* entry returns right after this */
SceUID sceKernelCreateSema(const char *n, SceUInt attr, int init, int max, void *opt) {
  pthread_mutex_lock(&obj_lock);
  for (int i = 0; i < MAX_OBJ; i++) if (!semas[i]) { semas[i] = malloc(sizeof(sem_t)); sem_init(semas[i], 0, init); pthread_mutex_unlock(&obj_lock); return 0x50000 + i; }
  pthread_mutex_unlock(&obj_lock); return -1;
}
int sceKernelWaitSema(SceUID id, int n, SceUInt *to) { for (int i = 0; i < n; i++) while (sem_wait(semas[id - 0x50000]) && errno == EINTR) {} return 0; }
int sceKernelSignalSema(SceUID id, int n) { for (int i = 0; i < n; i++) sem_post(semas[id - 0x50000]); return 0; }
int sceKernelDeleteSema(SceUID id) {
  pthread_mutex_lock(&obj_lock); sem_destroy(semas[id - 0x50000]); free(semas[id - 0x50000]); semas[id - 0x50000] = NULL; pthread_mutex_unlock(&obj_lock); return 0;
}
