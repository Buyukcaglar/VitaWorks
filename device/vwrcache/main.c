/*
 * vwrcache.skprx: read-ahead cache for SD2Vita single-sector reads (VitaWorks).
 *
 * Why: SceExfatfs reads folders (and small metadata) one 512-byte sector per card command, with no
 * shared folder cache: every file create re-reads the whole folder. With ~250 files in a folder
 * that is ~128 one-sector reads (~38 ms) per create (device/results/trace2.bin).
 *
 * What: hooks SceSdif's SD sector read/write exports (as IOStaging does). For the SD2Vita context
 * only, a 1-sector read is answered from a 16 KiB line that is filled with one command on a miss
 * (rcache.c). Larger reads and all writes go to the card unchanged.
 *
 * Coherence (rcache.h; stress-tested on the PC with bench/rcache_test.c, which also proves that a
 * missing generation check or missing write invalidation is caught):
 *   - every SD write bumps the generation and drops overlapping lines before AND after the write;
 *     a line filled while the generation changed is thrown away;
 *   - card re-initialisation, the four unidentified SceSdif calls SceSdstor imports, and any
 *     suspend/resume event drop the whole cache; lines also expire 2 s after filling.
 *
 * Never unloads (hooks stay until reboot). Status: ux0:data/vwbench/vwrcache_status.bin
 */
#include <psp2kern/kernel/modulemgr.h>
#include <psp2kern/kernel/sysmem.h>
#include <psp2kern/kernel/threadmgr.h>
#include <psp2kern/kernel/suspend.h>
#include <psp2kern/io/fcntl.h>
#include <taihen.h>
#include <string.h>
#include "rcache.h"

#define STATUS_PATH "ux0:data/vwbench/vwrcache_status.bin"

void *ksceSdifGetSdContextPartValidateSd(int sd_ctx_index);

static Rcache cache;
static SceKernelFastMutex mtx;
static void *sd2vita_ctx;
static SceUID data_block = -1;

static tai_hook_ref_t ref_read, ref_write, ref_init;
static SceUID hk_read_id = -1, hk_write_id = -1, hk_init_id = -1;

// SceSdif functions SceSdstor imports that are not in the NID database (control/status calls, no
// buffer argument as far as the call sites show). Hooked only to drop the cache, args passed as-is.
#define N_UNKNOWN 4
static const SceUInt32 UNKNOWN_NIDS[N_UNKNOWN] = {0x35BA9DF8, 0x6CC8E28D, 0x995748EA, 0xE091BA2E};
static tai_hook_ref_t ref_unk[N_UNKNOWN];
static SceUID hk_unk_id[N_UNKNOWN] = {-1, -1, -1, -1};

static void wait_ref(volatile tai_hook_ref_t *ref) {
  while (*ref == 0)
    ksceKernelDelayThread(100);
}

/* ---- rcache platform hooks ---- */
void rc_lock(void) { ksceKernelLockFastMutex(&mtx); }
void rc_unlock(void) { ksceKernelUnlockFastMutex(&mtx); }
uint32_t rc_now_us(void) { return ksceKernelGetSystemTimeLow(); }
int rc_dev_read(void *ctx, uint32_t sector, void *buf, uint32_t nsect) {
  return TAI_CONTINUE(int, ref_read, ctx, sector, buf, nsect);
}

/* ---- hooks ---- */
static int hk_read(void *ctx, SceUInt32 sector, void *base, SceUInt32 nsect) {
  wait_ref(&ref_read);
  if (ctx == sd2vita_ctx && nsect == 1)
    return rc_read1(&cache, ctx, sector, base);
  return TAI_CONTINUE(int, ref_read, ctx, sector, base, nsect);
}

static int hk_write(void *ctx, SceUInt32 sector, const void *base, SceUInt32 nsect) {
  wait_ref(&ref_write);
  if (ctx != sd2vita_ctx)
    return TAI_CONTINUE(int, ref_write, ctx, sector, base, nsect);
  rc_write_begin(&cache, sector, nsect);
  int ret = TAI_CONTINUE(int, ref_write, ctx, sector, base, nsect);
  rc_write_end(&cache, sector, nsect);
  return ret;
}

static int hk_init(SceUInt32 a, SceUInt32 b, SceUInt32 c, SceUInt32 d) {
  wait_ref(&ref_init);
  rc_invalidate_all(&cache);
  int ret = TAI_CONTINUE(int, ref_init, a, b, c, d);
  rc_invalidate_all(&cache);
  return ret;
}

// Unknown arity: take and forward 8 words (r0-r3 + 4 stack words; extra ones are ignored by the
// callee) and return 64 bits so a 64-bit result in r0:r1 survives.
#define UNK_HOOK(i)                                                                                 \
  static SceUInt64 hk_unk##i(SceUInt32 a, SceUInt32 b, SceUInt32 c, SceUInt32 d, SceUInt32 e,      \
                             SceUInt32 f, SceUInt32 g, SceUInt32 h) {                              \
    wait_ref(&ref_unk[i]);                                                                          \
    rc_invalidate_all(&cache);                                                                      \
    SceUInt64 r = TAI_CONTINUE(SceUInt64, ref_unk[i], a, b, c, d, e, f, g, h);                      \
    rc_invalidate_all(&cache);                                                                      \
    return r;                                                                                       \
  }
UNK_HOOK(0)
UNK_HOOK(1)
UNK_HOOK(2)
UNK_HOOK(3)
static void *const UNK_FUNCS[N_UNKNOWN] = {hk_unk0, hk_unk1, hk_unk2, hk_unk3};

static int sysevent(int resume, int eventid, void *args, void *opt) {
  rc_invalidate_all(&cache);  // suspend and resume both: the card may change while asleep
  return 0;
}

static void write_status(SceUInt32 step, SceUInt32 a, SceUInt32 b, SceUInt32 c) {
  SceUInt32 st[5] = {0x43525756, step, a, b, c};  // 'VWRC'
  SceUID fd = ksceIoOpen(STATUS_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
  if (fd >= 0) {
    ksceIoWrite(fd, st, sizeof(st));
    ksceIoClose(fd);
  }
}

int _start(SceSize args, void *argp) __attribute__((weak, alias("module_start")));
int module_start(SceSize args, void *argp) {
  sd2vita_ctx = ksceSdifGetSdContextPartValidateSd(1);
  if (!sd2vita_ctx) { write_status(1, 0, 0, 0); return SCE_KERNEL_START_FAILED; }

  data_block = ksceKernelAllocMemBlock("vwrcache", SCE_KERNEL_MEMBLOCK_TYPE_KERNEL_RW,
                                       RC_LINES * RC_LINE_SECT * RC_SECT, NULL);
  void *data = NULL;
  if (data_block < 0 || ksceKernelGetMemBlockBase(data_block, &data) < 0) {
    write_status(2, (SceUInt32)data_block, 0, 0);
    return SCE_KERNEL_START_FAILED;
  }
  int r = ksceKernelInitializeFastMutex(&mtx, "vwrcache", 0, NULL);
  if (r < 0) { write_status(3, r, 0, 0); ksceKernelFreeMemBlock(data_block); return SCE_KERNEL_START_FAILED; }
  rc_init(&cache, data);

  // Invalidation hooks first, so nothing can change the card unseen once reads are cached.
  // Any failure here: install nothing that caches, stay resident (hooks that did install are
  // pass-through + invalidate only), report.
  ksceKernelRegisterSysEventHandler("vwrcache", sysevent, NULL);
  hk_init_id = taiHookFunctionExportForKernel(KERNEL_PID, &ref_init, "SceSdif", 0x96D306FA, 0xC1271539, hk_init);
  int unk_ok = 0;
  for (int i = 0; i < N_UNKNOWN; i++) {
    hk_unk_id[i] = taiHookFunctionExportForKernel(KERNEL_PID, &ref_unk[i], "SceSdif", 0x96D306FA,
                                                  UNKNOWN_NIDS[i], UNK_FUNCS[i]);
    unk_ok += hk_unk_id[i] >= 0;
  }
  hk_write_id = taiHookFunctionExportForKernel(KERNEL_PID, &ref_write, "SceSdif", 0x96D306FA, 0xE0781171, hk_write);
  if (hk_init_id < 0 || unk_ok != N_UNKNOWN || hk_write_id < 0) {
    write_status(4, (SceUInt32)hk_init_id, (SceUInt32)unk_ok, (SceUInt32)hk_write_id);
    return SCE_KERNEL_START_SUCCESS;   // no read hook: nothing is ever served from the cache
  }
  // Reads last: only now can a read be answered from the cache.
  hk_read_id = taiHookFunctionExportForKernel(KERNEL_PID, &ref_read, "SceSdif", 0x96D306FA, 0xB9593652, hk_read);
  write_status(hk_read_id < 0 ? 5 : 6, (SceUInt32)hk_read_id, (SceUInt32)sd2vita_ctx, RC_LINES * RC_LINE_SECT * RC_SECT);
  return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize args, void *argp) {
  return SCE_KERNEL_STOP_CANCEL;
}
