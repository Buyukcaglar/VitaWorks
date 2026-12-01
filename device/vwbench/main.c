/* vwbench: on-device storage / CPU micro-benchmarks for VitaShell I/O tuning.
 * Results are appended to ux0:data/vwbench/results.txt (fetch it over VitaShell FTP).
 * The app exits by itself when finished (back to LiveArea). Clock is set to 444 MHz
 * like VitaShell does, so numbers are comparable. */
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/io/dirent.h>
#include <psp2/power.h>
#include <psp2/kernel/cpu.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <malloc.h>
#include <zlib.h>
#include <taihen.h>
#include <psp2/net/net.h>
#include <psp2/sysmodule.h>
#include <psp2/kernel/modulemgr.h>

#define DIR      "ux0:data/vwbench"
#define BIGFILE  DIR "/big.bin"
#define BIG_SIZE (64 * 1024 * 1024)

static SceUID logfd = -1;
static unsigned char *g_cmp, *g_dst; static unsigned long g_clen; static int g_n; /* set by bench_inflate */
static void logf_(const char *fmt, ...) {
  char buf[512]; va_list ap; va_start(ap, fmt); int n = vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
  if (logfd >= 0) sceIoWrite(logfd, buf, n);
}
static double now_s(void) { return sceKernelGetProcessTimeWide() / 1e6; }
static double mibs(double bytes, double s) { return s > 0 ? bytes / (1024.0 * 1024.0) / s : 0; }

static void bench_seq(void *buf) {
  static const int blocks[] = { 16 << 10, 64 << 10, 128 << 10, 256 << 10, 512 << 10, 1 << 20, 4 << 20 };
  logf_("# sequential %d MiB, write (open..close) then read, per block size\n", BIG_SIZE >> 20);
  logf_("block_kib,write_mibs,read_mibs\n");
  for (int i = 0; i < (int)(sizeof(blocks) / sizeof(blocks[0])); i++) {
    int bs = blocks[i];
    sceIoRemove(BIGFILE);
    double t = now_s();
    SceUID fd = sceIoOpen(BIGFILE, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) { logf_("open fail %08x\n", fd); return; }
    for (int off = 0; off < BIG_SIZE; off += bs) sceIoWrite(fd, buf, bs);
    sceIoClose(fd);
    double w = now_s() - t;
    t = now_s();
    fd = sceIoOpen(BIGFILE, SCE_O_RDONLY, 0);
    while (sceIoRead(fd, buf, bs) > 0) {}
    sceIoClose(fd);
    double r = now_s() - t;
    logf_("%d,%.2f,%.2f\n", bs >> 10, mibs(BIG_SIZE, w), mibs(BIG_SIZE, r));
  }
  sceIoRemove(BIGFILE);
}

static void bench_small(void *buf) {
  static const int sizes[] = { 0, 4 << 10, 32 << 10 };
  const int n = 400;
  char path[128];
  logf_("# small files: %d files per size, create+write+close, then remove\n", n);
  logf_("file_kib,create_files_per_s,create_ms_each,remove_files_per_s\n");
  sceIoMkdir(DIR "/small", 0777);
  for (int s = 0; s < 3; s++) {
    double t = now_s();
    for (int i = 0; i < n; i++) {
      snprintf(path, sizeof(path), DIR "/small/f%04d.bin", i);
      SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
      if (sizes[s]) sceIoWrite(fd, buf, sizes[s]);
      sceIoClose(fd);
    }
    double c = now_s() - t;
    t = now_s();
    for (int i = 0; i < n; i++) { snprintf(path, sizeof(path), DIR "/small/f%04d.bin", i); sceIoRemove(path); }
    double d = now_s() - t;
    logf_("%d,%.1f,%.2f,%.1f\n", sizes[s] >> 10, n / c, c * 1000 / n, n / d);
  }
  double t = now_s();
  for (int i = 0; i < 100; i++) { snprintf(path, sizeof(path), DIR "/small/d%03d", i); sceIoMkdir(path, 0777); }
  double m = now_s() - t;
  for (int i = 0; i < 100; i++) { snprintf(path, sizeof(path), DIR "/small/d%03d", i); sceIoRmdir(path); }
  sceIoRmdir(DIR "/small");
  logf_("# mkdir: %.2f ms each\n", m * 1000 / 100);
}

static void bench_inflate(void) {
  /* Same semi-compressible content shape as bench/mkvpk.py (~2:1 with deflate level 6). */
  const int n = 8 << 20;
  unsigned char *src = malloc(n), *dst = malloc(n);
  uLongf clen = compressBound(n);
  unsigned char *cmp = malloc(clen);
  unsigned int seed = 1;
  unsigned char words[512][12]; int wl[512];
  for (int i = 0; i < 512; i++) { wl[i] = 3 + (seed = seed * 1103515245 + 12345) % 10; for (int j = 0; j < wl[i]; j++) words[i][j] = (seed = seed * 1103515245 + 12345) >> 16; }
  for (int o = 0; o < n;) { int w = (seed = seed * 1103515245 + 12345) >> 16 & 511; for (int j = 0; j < wl[w] && o < n; j++) src[o++] = words[w][j]; }
  compress2(cmp, &clen, src, n, 6);
  double t = now_s();
  uLongf dlen = n;
  int r = uncompress(dst, &dlen, cmp, clen);
  double s = now_s() - t;
  logf_("# zlib inflate: %.2f MiB/s of output (ratio %.2f, rc=%d) -> CPU ceiling for deflated VPK entries\n",
        mibs(n, s), (double)n / clen, r);
  free(src);
  /* keep compressed data + output buffer for bench_overlap */
  g_cmp = cmp; g_clen = clen; g_dst = dst; g_n = n;
}

/* ---- overlap: can inflating on one thread run in parallel with card writes on another? ----
 * Answers why VitaShell's writer thread gained ~20% instead of ~2x: either both threads end
 * up on one core, or sceIoWrite on this storage burns CPU itself. Per scenario we log the
 * write and inflate rates, the writer's CPU time / wall time, and which cores ran what. */
#define OVL_WRITE_BYTES (48 * 1024 * 1024)
#define OVL_BLOCK       (128 * 1024)

typedef struct {
  void *buf;
  volatile int done;
  double wall_s, cpu_s;
  int cpu_id, mask;
} OverlapWriter;

static double thread_cpu_s(SceKernelThreadInfo *info) {
  memset(info, 0, sizeof(*info));
  info->size = sizeof(*info);
  sceKernelGetThreadInfo(sceKernelGetThreadId(), info);
  return info->runClocks / 1e6; /* SceKernelSysClock is in microseconds */
}

static int overlap_writer(SceSize args, void *argp) {
  OverlapWriter *w = *(OverlapWriter **)argp;
  SceKernelThreadInfo info;
  double c0 = thread_cpu_s(&info), t0 = now_s();
  SceUID fd = sceIoOpen(BIGFILE, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
  for (int off = 0; fd >= 0 && off < OVL_WRITE_BYTES; off += OVL_BLOCK)
    sceIoWrite(fd, w->buf, OVL_BLOCK);
  if (fd >= 0) sceIoClose(fd);
  w->wall_s = now_s() - t0;
  w->cpu_s = thread_cpu_s(&info) - c0;
  w->cpu_id = info.lastExecutedCpuId;
  w->mask = info.currentCpuAffinityMask;
  w->done = 1;
  return sceKernelExitDeleteThread(0);
}

/* writer_mask < 0: no writer (inflate only). main_mask/writer_mask 0 = default affinity.
 * inflate_iters > 0: that many rounds; 0: inflate while the writer runs; -1: no inflate (write only). */
static void overlap_case(const char *name, void *wbuf, int main_mask, int writer_mask, int inflate_iters) {
  SceUID me = sceKernelGetThreadId();
  int old_mask = sceKernelGetThreadCpuAffinityMask(me);
  if (main_mask) sceKernelChangeThreadCpuAffinityMask(me, main_mask);
  sceKernelDelayThread(1000); /* let the scheduler apply it */

  OverlapWriter w; memset(&w, 0, sizeof(w)); w.buf = wbuf;
  OverlapWriter *wp = &w;
  SceUID thid = -1;
  sceIoRemove(BIGFILE);
  if (writer_mask >= 0) {
    /* Higher priority than the inflating main thread (lower value = higher): the Vita does not
     * time-slice equal-priority threads, so on a shared core an equal-priority writer would
     * never run while main inflates (this hung v2 of the app). */
    thid = sceKernelCreateThread("ovl_writer", overlap_writer, 0x100000F0, 0x10000, 0, writer_mask, NULL);
    if (thid < 0 || sceKernelStartThread(thid, sizeof(wp), &wp) < 0) {
      logf_("%s,thread start failed 0x%08x\n", name, thid);
      sceKernelChangeThreadCpuAffinityMask(me, old_mask);
      return;
    }
  }

  SceKernelThreadInfo info;
  double c0 = thread_cpu_s(&info), t0 = now_s();
  double inflated = 0;
  int iters = 0;
  /* 120 s guard: a stuck writer must never hang the app again */
  while ((inflate_iters > 0 ? iters < inflate_iters : inflate_iters == 0 && !w.done) && now_s() - t0 < 120) {
    uLongf dlen = g_n;
    uncompress(g_dst, &dlen, g_cmp, g_clen);
    inflated += dlen; iters++;
  }
  double inf_wall = now_s() - t0, inf_cpu = thread_cpu_s(&info) - c0;
  int main_cpu = info.lastExecutedCpuId;
  if (thid >= 0) sceKernelWaitThreadEnd(thid, NULL, NULL);
  sceKernelChangeThreadCpuAffinityMask(me, old_mask);

  logf_("%s,%.2f,%.2f,%.0f,%.0f,%d,%d,0x%05x,0x%05x\n", name,
        writer_mask >= 0 ? mibs(OVL_WRITE_BYTES, w.wall_s) : 0.0, mibs(inflated, inf_wall),
        writer_mask >= 0 && w.wall_s > 0 ? 100 * w.cpu_s / w.wall_s : 0.0,
        inf_wall > 0 ? 100 * inf_cpu / inf_wall : 0.0,
        main_cpu, writer_mask >= 0 ? w.cpu_id : -1, main_mask, writer_mask >= 0 ? w.mask : 0);
}

static void bench_overlap(void *wbuf) {
  logf_("# overlap: %d MiB card write on a 2nd thread vs zlib inflate on the main thread\n", OVL_WRITE_BYTES >> 20);
  logf_("case,write_mibs,inflate_mibs,writer_cpu_pct,inflater_cpu_pct,main_core,writer_core,main_mask,writer_mask\n");
  overlap_case("inflate_only", wbuf, 0, -1, 4);
  overlap_case("write_only", wbuf, 0, 0, -1);
  overlap_case("both_default", wbuf, 0, 0, 0);
  overlap_case("both_core0_vs_core1", wbuf, SCE_KERNEL_CPU_MASK_USER_0, SCE_KERNEL_CPU_MASK_USER_1, 0);
  overlap_case("both_core0_vs_core2", wbuf, SCE_KERNEL_CPU_MASK_USER_0, SCE_KERNEL_CPU_MASK_USER_2, 0);
  overlap_case("both_same_core0", wbuf, SCE_KERNEL_CPU_MASK_USER_0, SCE_KERNEL_CPU_MASK_USER_0, 0);
  sceIoRemove(BIGFILE);
}

/* Keep the Vita from auto-suspending mid-benchmark (a suspend invalidates the timings). */
static int power_tick_thread(SceSize args, void *argp) {
  while (1) {
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
    sceKernelDelayThread(5 * 1000 * 1000);
  }
  return 0;
}

/* ---- trace mode: load vwtrace.skprx, run a short scripted set of file operations, keep a
 * timestamped op log (same clock as the kernel trace) so card commands can be attributed. ---- */
#define TRACE_DIR  DIR "/tdir"
#define MAX_OPS    1024
#define T() ((SceUInt32)sceKernelGetSystemTimeWide())  /* system time, us: same clock as the kernel trace */
enum { OP_MARK, OP_OPEN, OP_WRITE, OP_CLOSE, OP_MKDIR, OP_REMOVE, OP_RMDIR, OP_GETSTAT, OP_READ };
static const char *op_names[] = {"mark", "open", "write", "close", "mkdir", "remove", "rmdir", "getstat", "read"};
typedef struct { SceUInt32 t0, t1; int op, phase, idx, ret, bytes; } OpRec;
static OpRec ops[MAX_OPS];
static int n_ops;
static const char *phase_names[] = {"idle", "create_empty", "create_4k", "create_256k", "mkdir", "getstat",
                                    "read_4k", "remove", "rmdir", "idle_end", "grow_create", "read_64k",
                                    "read_256k", "grow_remove"};

static int op_rec(int op, int phase, int idx, SceUInt32 t0, int ret, int bytes) {
  if (n_ops < MAX_OPS)
    ops[n_ops++] = (OpRec){t0, T(), op, phase, idx, ret, bytes};
  return ret;
}

static void trace_files(int phase, int n, int size, void *buf) {
  char path[128];
  for (int i = 0; i < n; i++) {
    snprintf(path, sizeof(path), TRACE_DIR "/p%d_%03d.bin", phase, i);
    SceUInt32 t = T();
    SceUID fd = op_rec(OP_OPEN, phase, i, t, sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777), 0);
    if (fd < 0) continue;
    for (int off = 0; off < size; off += 128 * 1024) {
      int len = size - off < 128 * 1024 ? size - off : 128 * 1024;
      t = T(); op_rec(OP_WRITE, phase, i, t, sceIoWrite(fd, buf, len), len);
    }
    t = T(); op_rec(OP_CLOSE, phase, i, t, sceIoClose(fd), 0);
  }
}

/* Number of entries in a folder (excluding . and ..), or < 0 on error. */
static int count_entries(const char *dir) {
  SceUID d = sceIoDopen(dir);
  if (d < 0) return d;
  SceIoDirent e;
  int n = 0;
  while (sceIoDread(d, &e) > 0)
    if (strcmp(e.d_name, ".") && strcmp(e.d_name, "..")) n++;
  sceIoDclose(d);
  return n;
}

/* Correctness check of a freshly made folder: lists as empty, takes a sub-folder and a file whose
 * 4 KiB pattern reads back intact, then everything removes cleanly. Returns 0 if all good. */
static int verify_new_dir(const char *dir, int seed) {
  char sub[128], file[128];
  static unsigned char wbuf[4096], rbuf[4096];
  int bad = 0;
  if (count_entries(dir) != 0) bad |= 1;
  for (int i = 0; i < 4096; i++) wbuf[i] = (unsigned char)(i * 7 + seed);
  snprintf(sub, sizeof(sub), "%s/s", dir);
  snprintf(file, sizeof(file), "%s/s/f.bin", dir);
  if (sceIoMkdir(sub, 0777) < 0) bad |= 2;
  if (count_entries(sub) != 0) bad |= 4;
  SceUID fd = sceIoOpen(file, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
  if (fd < 0 || sceIoWrite(fd, wbuf, 4096) != 4096) bad |= 8;
  if (fd >= 0) sceIoClose(fd);
  if (count_entries(dir) != 1 || count_entries(sub) != 1) bad |= 16;
  fd = sceIoOpen(file, SCE_O_RDONLY, 0);
  memset(rbuf, 0, sizeof(rbuf));
  if (fd < 0 || sceIoRead(fd, rbuf, 4096) != 4096 || memcmp(wbuf, rbuf, 4096)) bad |= 32;
  if (fd >= 0) sceIoClose(fd);
  if (sceIoRemove(file) < 0 || sceIoRmdir(sub) < 0) bad |= 64;
  if (count_entries(dir) != 0) bad |= 128;
  return bad;
}

/* Script 2: file-create cost as one folder fills up, and read command sizes per read size. */
#define GROW_N 300
static void script2(void *buf) {
  char path[128];
  SceUInt32 t;
  sceIoMkdir(TRACE_DIR "/g", 0777);
  for (int i = 0; i < GROW_N; i++) {
    snprintf(path, sizeof(path), TRACE_DIR "/g/f%03d.bin", i);
    t = T(); SceUID fd = op_rec(OP_OPEN, 10, i, t, sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777), 0);
    if (fd >= 0) { t = T(); op_rec(OP_CLOSE, 10, i, t, sceIoClose(fd), 0); }
  }
  trace_files(3, 4, 256 * 1024, buf);
  for (int i = 0; i < 4; i++) {
    snprintf(path, sizeof(path), TRACE_DIR "/p3_%03d.bin", i);
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) continue;
    t = T(); op_rec(OP_READ, 6, i, t, sceIoRead(fd, buf, 4096), 4096);              /* 4 KiB at 0 */
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    for (int k = 0; k < 4; k++) {                                                  /* 4 x 64 KiB */
      t = T(); op_rec(OP_READ, 11, i * 4 + k, t, sceIoRead(fd, buf, 64 * 1024), 64 * 1024);
    }
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    t = T(); op_rec(OP_READ, 12, i, t, sceIoRead(fd, buf, 256 * 1024), 256 * 1024); /* whole */
    sceIoClose(fd);
  }
  for (int i = 0; i < GROW_N; i++) {
    snprintf(path, sizeof(path), TRACE_DIR "/g/f%03d.bin", i);
    t = T(); op_rec(OP_REMOVE, 13, i, t, sceIoRemove(path), 0);
  }
  for (int i = 0; i < 4; i++) {
    snprintf(path, sizeof(path), TRACE_DIR "/p3_%03d.bin", i);
    t = T(); op_rec(OP_REMOVE, 7, i, t, sceIoRemove(path), 0);
  }
  sceIoRmdir(TRACE_DIR "/g");
}

static void trace_mode(void *buf, int fix, int script, int rc) {
  char path[128];
  SceIoStat st;
  sceIoRemove(DIR "/trace.bin");
  sceIoMkdir(TRACE_DIR, 0777);
  if (fix) {
    /* Before vwtrace: the patch checks the driver's original code bytes, which any earlier hook on
     * the same function (vwtrace's observer) would have changed. vwtrace's observer then sees
     * changed bytes and stays off; its SD trace still runs. */
    SceUID m2 = taiLoadStartKernelModule("ux0:app/VWBENCH01/vwmkdir.skprx", 0, NULL, 0);
    logf_("# fix mode: taiLoadStartKernelModule(vwmkdir) -> 0x%08x\n", m2);
  }
  logf_("# trace mode: loading vwtrace.skprx\n");
  SceUID mod = taiLoadStartKernelModule("ux0:app/VWBENCH01/vwtrace.skprx", 0, NULL, 0);
  logf_("# taiLoadStartKernelModule -> 0x%08x\n", mod);
  if (mod < 0) return;
  if (rc) {
    /* After vwtrace: the newest hook runs first, so vwtrace sits below the cache and records the
     * commands that actually reach the card (line fills instead of 1-sector reads). */
    SceUID m3 = taiLoadStartKernelModule("ux0:app/VWBENCH01/vwrcache.skprx", 0, NULL, 0);
    logf_("# rcache mode: taiLoadStartKernelModule(vwrcache) -> 0x%08x\n", m3);
  }

  SceUInt32 t = T();
  sceKernelDelayThread(2 * 1000 * 1000);  /* background traffic baseline */
  op_rec(OP_MARK, 0, 0, t, 0, 0);

  if (script == 2) {
    script2(buf);
    goto script_done;
  }
  trace_files(1, 30, 0, buf);
  trace_files(2, 30, 4096, buf);
  trace_files(3, 20, 256 * 1024, buf);

  for (int i = 0; i < 10; i++) {
    snprintf(path, sizeof(path), TRACE_DIR "/d%02d", i);
    t = T(); op_rec(OP_MKDIR, 4, i, t, sceIoMkdir(path, 0777), 0);
  }
  int verify_bad = 0;
  for (int i = 0; i < 10; i++) {
    snprintf(path, sizeof(path), TRACE_DIR "/d%02d", i);
    int b = verify_new_dir(path, i);
    if (b) { verify_bad++; logf_("# VERIFY FAILED %s flags 0x%02x\n", path, b); }
  }
  logf_("# new-folder verify: %d/10 failed\n", verify_bad);
  for (int i = 0; i < 30; i++) {
    snprintf(path, sizeof(path), TRACE_DIR "/p2_%03d.bin", i);
    t = T(); op_rec(OP_GETSTAT, 5, i, t, sceIoGetstat(path, &st), 0);
  }
  for (int i = 0; i < 30; i++) {
    snprintf(path, sizeof(path), TRACE_DIR "/p2_%03d.bin", i);
    t = T(); SceUID fd = op_rec(OP_OPEN, 6, i, t, sceIoOpen(path, SCE_O_RDONLY, 0), 0);
    if (fd < 0) continue;
    t = T(); op_rec(OP_READ, 6, i, t, sceIoRead(fd, buf, 4096), 4096);
    t = T(); op_rec(OP_CLOSE, 6, i, t, sceIoClose(fd), 0);
  }
  for (int p = 1; p <= 3; p++)
    for (int i = 0; i < (p == 3 ? 20 : 30); i++) {
      snprintf(path, sizeof(path), TRACE_DIR "/p%d_%03d.bin", p, i);
      t = T(); op_rec(OP_REMOVE, 7, i, t, sceIoRemove(path), 0);
    }
  for (int i = 0; i < 10; i++) {
    snprintf(path, sizeof(path), TRACE_DIR "/d%02d", i);
    t = T(); op_rec(OP_RMDIR, 8, i, t, sceIoRmdir(path), 0);
  }
script_done:
  t = T();
  sceKernelDelayThread(2 * 1000 * 1000);
  op_rec(OP_MARK, 9, 0, t, 0, 0);
  sceIoRmdir(TRACE_DIR);

  /* the kernel module writes trace.bin when its 60 s window ends */
  int waited = 0;
  while (sceIoGetstat(DIR "/trace.bin", &st) < 0 && waited < 90) {
    sceKernelDelayThread(1000 * 1000);
    waited++;
  }
  sceKernelDelayThread(1000 * 1000);
  logf_("# trace.bin %s after %d s wait\n", waited < 90 ? "present" : "MISSING", waited);

  SceUID fd = sceIoOpen(DIR "/trace_ops.csv", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
  if (fd >= 0) {
    char line[160];
    int len = snprintf(line, sizeof(line), "t0_us,t1_us,op,phase,idx,ret,bytes\n");
    sceIoWrite(fd, line, len);
    for (int i = 0; i < n_ops; i++) {
      OpRec *o = &ops[i];
      len = snprintf(line, sizeof(line), "%u,%u,%s,%s,%d,0x%08x,%d\n", (unsigned)o->t0, (unsigned)o->t1,
                     op_names[o->op], phase_names[o->phase], o->idx, (unsigned)o->ret, o->bytes);
      sceIoWrite(fd, line, len);
    }
    sceIoClose(fd);
  }
  logf_("# trace mode done: %d ops logged\n", n_ops);
}

int main(void) {
  SceUID tick = sceKernelCreateThread("power_tick", power_tick_thread, 0x10000100, 0x4000, 0, 0, NULL);
  if (tick >= 0) sceKernelStartThread(tick, 0, NULL);
  scePowerSetArmClockFrequency(444);
  scePowerSetBusClockFrequency(222);
  sceIoMkdir("ux0:data", 0777);
  sceIoMkdir(DIR, 0777);
  logfd = sceIoOpen(DIR "/results.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
  logf_("=== vwbench run, arm=%d MHz bus=%d MHz ===\n", scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency());
  void *buf = memalign(4096, 4 << 20);
  memset(buf, 0xA5, 4 << 20);
  /* ux0:data/vwbench/only_overlap present: skip the long storage tests */
  SceIoStat st;
  /* agent_test: run the vwagent remote agent inside this app (no boot-path risk): load its
   * kernel half, bring the network up, load the SceShell plugin into this process, then idle. */
  if (sceIoGetstat(DIR "/agent_test", &st) >= 0) {
    SceUID k = taiLoadStartKernelModule("ux0:app/VWBENCH01/vwagent.skprx", 0, NULL, 0);
    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    static char netmem[1024 * 1024];
    SceNetInitParam np = {netmem, sizeof(netmem), 0};
    int n = sceNetInit(&np);
    SceUID u = sceKernelLoadStartModule("ux0:app/VWBENCH01/vwagent.suprx", 0, NULL, 0, NULL, NULL);
    logf_("# agent_test: kernel 0x%08x net 0x%08x plugin 0x%08x\n", k, n, u);
    sceIoClose(logfd);
    for (;;) {
      sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
      sceKernelDelayThread(5 * 1000 * 1000);
    }
  }
  /* ux0:data/vwbench/dump_mode present: only load vwdump.skprx (read-only copy of kernel modules'
   * code to ux0:data/vwbench/dump/; it unloads itself right away) */
  if (sceIoGetstat(DIR "/dump_mode", &st) >= 0) {
    SceUID mod = taiLoadStartKernelModule("ux0:app/VWBENCH01/vwdump.skprx", 0, NULL, 0);
    logf_("# dump mode: taiLoadStartKernelModule(vwdump) -> 0x%08x\n=== done ===\n\n", mod);
    sceIoClose(logfd);
    sceKernelExitProcess(0);
    return 0;
  }
  /* ux0:data/vwbench/trace_mode present: only the kernel-traced file operation script */
  /* mkdir_only: just load vwmkdir.skprx and exit; it stays active until reboot */
  if (sceIoGetstat(DIR "/mkdir_only", &st) >= 0) {
    SceUID m = taiLoadStartKernelModule("ux0:app/VWBENCH01/vwmkdir.skprx", 0, NULL, 0);
    logf_("# mkdir_only: taiLoadStartKernelModule(vwmkdir) -> 0x%08x\n=== done ===\n\n", m);
    sceIoClose(logfd);
    sceKernelExitProcess(0);
    return 0;
  }
  /* rcache_only: just load vwrcache.skprx and exit; it stays active until reboot */
  if (sceIoGetstat(DIR "/rcache_only", &st) >= 0) {
    SceUID m = taiLoadStartKernelModule("ux0:app/VWBENCH01/vwrcache.skprx", 0, NULL, 0);
    logf_("# rcache_only: taiLoadStartKernelModule(vwrcache) -> 0x%08x\n=== done ===\n\n", m);
    sceIoClose(logfd);
    sceKernelExitProcess(0);
    return 0;
  }
  /* trace_mode: trace only; fix_mode: trace + vwmkdir.skprx (faster exFAT mkdir) */
  int fix = sceIoGetstat(DIR "/fix_mode", &st) >= 0;
  /* trace2_mode: traced script 2 (create cost as a folder fills up, read command sizes) */
  int script = sceIoGetstat(DIR "/trace2_mode", &st) >= 0 ? 2 : 1;
  /* rcache_mode: script 2 traced with vwrcache.skprx (read-ahead cache) loaded on top */
  int rc = sceIoGetstat(DIR "/rcache_mode", &st) >= 0;
  if (rc) script = 2;
  if (fix || rc || script == 2 || sceIoGetstat(DIR "/trace_mode", &st) >= 0) {
    trace_mode(buf, fix, script, rc);
    logf_("=== done ===\n\n");
    sceIoClose(logfd);
    sceKernelExitProcess(0);
    return 0;
  }
  if (sceIoGetstat(DIR "/only_overlap", &st) < 0) {
    bench_seq(buf);
    bench_small(buf);
  }
  bench_inflate();
  bench_overlap(buf);
  logf_("=== done ===\n\n");
  sceIoClose(logfd);
  free(buf);
  sceKernelExitProcess(0);
  return 0;
}
