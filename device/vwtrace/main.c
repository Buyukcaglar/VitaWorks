/*
 * vwtrace.skprx: trace-only SD sector I/O recorder (VitaWorks).
 *
 * Hooks SceSdif's SD sector read/write exports (the same two IOStaging hooks) and records, for every
 * call: start time, duration, sector, sector count, device (SD2Vita or not), return code.
 * Every call is passed through unchanged; the hooks never touch arguments or data.
 *
 * Loaded at runtime by the vwbench app (taiLoadStartKernelModule), never from a taiHEN config.
 * It records for TRACE_WINDOW_US after load (or until the buffer is full), then a kernel thread
 * writes ux0:data/vwbench/trace.bin. The hooks stay installed (pass-through only) until reboot:
 * releasing a hook while another thread may be inside it is unsafe.
 *
 * trace.bin: TraceHeader, then `count` TraceRecord. op 4 records come from the exFAT mkdir observer.
 */
#include <psp2kern/kernel/modulemgr.h>
#include <psp2kern/kernel/sysmem.h>
#include <psp2kern/kernel/threadmgr.h>
#include <psp2kern/io/fcntl.h>
#include <taihen.h>
#include <string.h>

int module_get_offset(SceUID pid, SceUID modid, int segidx, size_t offset, uintptr_t *addr);

#define TRACE_WINDOW_US (60u * 1000u * 1000u)
#define MAX_RECORDS     (16 * 1024)
#define TRACE_PATH      "ux0:data/vwbench/trace.bin"
#define STATUS_PATH     "ux0:data/vwbench/trace_status.bin"

void *ksceSdifGetSdContextPartValidateSd(int sd_ctx_index);

typedef struct {
  SceUInt32 magic;        // 'VWTR'
  SceUInt32 version;      // 1
  SceUInt32 count;        // records written
  SceUInt32 dropped;      // SD2Vita calls not recorded (buffer full)
  SceUInt32 unmatched;    // recorded calls whose context is not the SD2Vita's
  SceUInt32 t0;           // ksceKernelGetSystemTimeLow() at load, us
  SceUInt32 sd2vita_ctx;  // context pointer the filter matched
  SceUInt32 record_size;
} TraceHeader;

typedef struct {
  SceUInt32 t_start;  // us, system time (same clock as user sceKernelGetSystemTimeLow)
  SceUInt32 dur;      // us
  SceUInt32 sector;
  SceUInt32 nsect;
  SceInt32 ret;
  SceUInt32 op;       // bit0: 1 write / 0 read; bit1: context is the SD2Vita's
  SceUInt32 ctx;      // context pointer passed to the call
} TraceRecord;

/* ---- exFAT mkdir observer (pass-through) ----
 * SceExfatfs (fw 3.74, module NID 0x062E807B) text offsets, from device/results/dump analysis:
 *   0x14700 write_unit(cluster, idx, fs, buf): writes fs->unit (+0x420) bytes at
 *           data_start(+0xC) + hdr(+0x10,u16) + (cluster-2)*spc(+0xC0) + idx*(unit >> shift(+0xB8))
 *   0x8A14  the mkdir loop's call (units 1..n-1 of a new folder cluster); returns to 0x8A18.
 * Records every write_unit call with the sector it predicts, so a run with the SD trace can check
 * the prediction against what was really written. Hooked only if module NID and code bytes match. */
#define EXFAT_NID_374      0x062E807B
#define OFF_WRITE_UNIT     0x14700
#define OFF_MKDIR_LOOP     0x8A06
static const unsigned char SIG_WRITE_UNIT[] = {0xf0, 0xb5, 0x83, 0xb0, 0xd2, 0xf8, 0xb4, 0x40,
                                               0x02, 0x2c, 0x2d, 0xd0, 0xd2, 0xf8, 0xa4, 0x40};
static const unsigned char SIG_MKDIR_LOOP[] = {0xc6, 0xf8, 0x4c, 0x41, 0x48, 0x46, 0x21, 0x46,
                                               0x32, 0x46, 0xd6, 0xf8, 0x28, 0x31, 0x0b, 0xf0,
                                               0x74, 0xfe, 0x00, 0x28, 0xf0, 0xd0, 0x04, 0x46};
static tai_hook_ref_t ref_unit;
static SceUID hook_unit = -1;
static uintptr_t exfat_text;

static tai_hook_ref_t ref_read, ref_write;
static SceUID hook_read = -1, hook_write = -1;
static SceUID buf_block = -1;
static TraceRecord *records;
static void *sd2vita_ctx;
static volatile int recording;
static volatile SceUInt32 next_idx, dropped, unmatched, inflight;
static SceUInt32 t0;

// taiHEN can make a hook live before it stores the hook ref (see IOStaging's sdif.c), so a very
// early call must wait for the ref before it can pass through.
static void wait_ref(volatile tai_hook_ref_t *ref) {
  while (*ref == 0)
    ksceKernelDelayThread(100);
}

static void record(int op, void *ctx, SceUInt32 sector, SceUInt32 nsect, SceUInt32 t_start, int ret) {
  SceUInt32 t_end = ksceKernelGetSystemTimeLow();
  if (ctx != sd2vita_ctx)
    __atomic_fetch_add(&unmatched, 1, __ATOMIC_RELAXED);
  SceUInt32 i = __atomic_fetch_add(&next_idx, 1, __ATOMIC_RELAXED);
  if (i >= MAX_RECORDS) {
    __atomic_fetch_add(&dropped, 1, __ATOMIC_RELAXED);
    return;
  }
  TraceRecord *r = &records[i];
  r->t_start = t_start;
  r->dur = t_end - t_start;
  r->sector = sector;
  r->nsect = nsect;
  r->ret = ret;
  r->op = op | (ctx == sd2vita_ctx ? 2 : 0);
  r->ctx = (SceUInt32)ctx;
}

static int hk_read(void *ctx, SceUInt32 sector, void *base, SceUInt32 nsect) {
  wait_ref(&ref_read);
  // Count as in flight before checking `recording`, so the dump thread (which clears
  // `recording` and then waits for inflight == 0) never snapshots a half-written record.
  __atomic_fetch_add(&inflight, 1, __ATOMIC_SEQ_CST);
  if (!recording) {
    __atomic_fetch_sub(&inflight, 1, __ATOMIC_SEQ_CST);
    return TAI_CONTINUE(int, ref_read, ctx, sector, base, nsect);
  }
  SceUInt32 t = ksceKernelGetSystemTimeLow();
  int ret = TAI_CONTINUE(int, ref_read, ctx, sector, base, nsect);
  record(0, ctx, sector, nsect, t, ret);
  __atomic_fetch_sub(&inflight, 1, __ATOMIC_SEQ_CST);
  return ret;
}

static int hk_write(void *ctx, SceUInt32 sector, const void *base, SceUInt32 nsect) {
  wait_ref(&ref_write);
  // Count as in flight before checking `recording`, so the dump thread (which clears
  // `recording` and then waits for inflight == 0) never snapshots a half-written record.
  __atomic_fetch_add(&inflight, 1, __ATOMIC_SEQ_CST);
  if (!recording) {
    __atomic_fetch_sub(&inflight, 1, __ATOMIC_SEQ_CST);
    return TAI_CONTINUE(int, ref_write, ctx, sector, base, nsect);
  }
  SceUInt32 t = ksceKernelGetSystemTimeLow();
  int ret = TAI_CONTINUE(int, ref_write, ctx, sector, base, nsect);
  record(1, ctx, sector, nsect, t, ret);
  __atomic_fetch_sub(&inflight, 1, __ATOMIC_SEQ_CST);
  return ret;
}

static void record_raw(SceUInt32 t, SceUInt32 dur, SceUInt32 sector, SceUInt32 nsect, SceInt32 ret,
                       SceUInt32 op, SceUInt32 ctx) {
  SceUInt32 i = __atomic_fetch_add(&next_idx, 1, __ATOMIC_RELAXED);
  if (i >= MAX_RECORDS) {
    __atomic_fetch_add(&dropped, 1, __ATOMIC_RELAXED);
    return;
  }
  records[i] = (TraceRecord){t, dur, sector, nsect, ret, op, ctx};
}

// Observer record (op = 4): t_start = call time, dur = return address - SceExfatfs text base,
// sector = predicted first sector (exFAT, cluster >= 2; else 0xFFFFFFFF), nsect = sectors per unit
// | spc << 16, ret = idx, ctx = cluster. Never changes the call.
static int hk_write_unit(SceUInt32 cluster, SceUInt32 idx, void *fs, void *buf) {
  uintptr_t lr = (uintptr_t)__builtin_return_address(0);
  wait_ref(&ref_unit);
  __atomic_fetch_add(&inflight, 1, __ATOMIC_SEQ_CST);
  if (recording) {
    SceUInt32 type = *(SceUInt32 *)((char *)fs + 0xB4);
    SceUInt32 spc = *(SceUInt32 *)((char *)fs + 0xC0);
    SceUInt32 shift = *(SceUInt32 *)((char *)fs + 0xB8);
    SceUInt32 unit = *(SceUInt32 *)((char *)fs + 0x420);
    SceUInt32 spu = shift < 32 ? unit >> shift : 0;
    SceUInt32 pred = 0xFFFFFFFF;
    if (type == 2 && cluster >= 2) {
      SceUInt64 lba = (SceUInt64)*(SceUInt32 *)((char *)fs + 0xC) + *(SceUInt16 *)((char *)fs + 0x10) +
                      (SceUInt64)(cluster - 2) * spc + (SceUInt64)idx * spu;
      pred = (SceUInt32)lba;
    }
    record_raw(ksceKernelGetSystemTimeLow(), (SceUInt32)(lr - exfat_text), pred, (spu & 0xFFFF) | (spc << 16),
               (SceInt32)idx, 4, cluster);
  }
  int ret = TAI_CONTINUE(int, ref_unit, cluster, idx, fs, buf);
  __atomic_fetch_sub(&inflight, 1, __ATOMIC_SEQ_CST);
  return ret;
}

// Returns the hook UID, or < 0 (status codes 0x5xxxxxxx-style are not used; caller logs value).
static int hook_exfat_observer(void) {
  tai_module_info_t ti = {0};
  ti.size = sizeof(ti);
  int r = taiGetModuleInfoForKernel(KERNEL_PID, "SceExfatfs", &ti);
  if (r < 0) return r;
  if (ti.module_nid != EXFAT_NID_374) return -2;
  if (module_get_offset(KERNEL_PID, ti.modid, 0, 0, &exfat_text) < 0) return -3;
  if (memcmp((void *)(exfat_text + OFF_WRITE_UNIT), SIG_WRITE_UNIT, sizeof(SIG_WRITE_UNIT)) != 0) return -4;
  if (memcmp((void *)(exfat_text + OFF_MKDIR_LOOP), SIG_MKDIR_LOOP, sizeof(SIG_MKDIR_LOOP)) != 0) return -5;
  return taiHookFunctionOffsetForKernel(KERNEL_PID, &ref_unit, ti.modid, 0, OFF_WRITE_UNIT, 1, hk_write_unit);
}

static int dump_thread(SceSize args, void *argp) {
  while (recording && ksceKernelGetSystemTimeLow() - t0 < TRACE_WINDOW_US && next_idx < MAX_RECORDS)
    ksceKernelDelayThread(100 * 1000);

  recording = 0;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  while (inflight)  // let calls that started while recording finish their record
    ksceKernelDelayThread(1000);

  SceUInt32 count = next_idx < MAX_RECORDS ? next_idx : MAX_RECORDS;
  TraceHeader h = {0x52545756, 1, count, dropped, unmatched, t0, (SceUInt32)sd2vita_ctx, sizeof(TraceRecord)};

  SceUID fd = ksceIoOpen(TRACE_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
  if (fd >= 0) {
    ksceIoWrite(fd, &h, sizeof(h));
    ksceIoWrite(fd, records, count * sizeof(TraceRecord));
    ksceIoClose(fd);
  }
  // The record buffer stays allocated: a late hook call must never write to freed memory.
  return 0;
}

int _start(SceSize args, void *argp) __attribute__((weak, alias("module_start")));
// Startup diagnostics, written before any hook is installed: 'VWST', step reached, values.
static void write_status(SceUInt32 step, SceUInt32 a, SceUInt32 b, SceUInt32 c) {
  SceUInt32 st[5] = {0x54535756, step, a, b, c};
  SceUID fd = ksceIoOpen(STATUS_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
  if (fd >= 0) {
    ksceIoWrite(fd, st, sizeof(st));
    ksceIoClose(fd);
  }
}

int module_start(SceSize args, void *argp) {
  // NULL is not fatal: every SD-type call is then recorded, with the "SD2Vita" flag clear.
  sd2vita_ctx = ksceSdifGetSdContextPartValidateSd(1);

  buf_block = ksceKernelAllocMemBlock("vwtrace", SCE_KERNEL_MEMBLOCK_TYPE_KERNEL_RW,
                                      (MAX_RECORDS * sizeof(TraceRecord) + 0xFFF) & ~0xFFF, NULL);
  int base_ret = buf_block < 0 ? buf_block : ksceKernelGetMemBlockBase(buf_block, (void **)&records);
  if (base_ret < 0) {
    write_status(1, (SceUInt32)sd2vita_ctx, (SceUInt32)buf_block, (SceUInt32)base_ret);
    return SCE_KERNEL_START_FAILED;
  }

  SceUID th = ksceKernelCreateThread("vwtrace_dump", dump_thread, 0x10000100, 0x4000, 0, 0, NULL);
  if (th < 0) {
    write_status(2, (SceUInt32)sd2vita_ctx, (SceUInt32)buf_block, (SceUInt32)th);
    ksceKernelFreeMemBlock(buf_block);
    return SCE_KERNEL_START_FAILED;
  }
  write_status(3, (SceUInt32)sd2vita_ctx, (SceUInt32)buf_block, (SceUInt32)th);

  t0 = ksceKernelGetSystemTimeLow();
  recording = 1;

  hook_read = taiHookFunctionExportForKernel(KERNEL_PID, &ref_read, "SceSdif", 0x96D306FA, 0xB9593652, hk_read);
  hook_write = taiHookFunctionExportForKernel(KERNEL_PID, &ref_write, "SceSdif", 0x96D306FA, 0xE0781171, hk_write);
  if (hook_read < 0 || hook_write < 0) {
    write_status(4, (SceUInt32)sd2vita_ctx, (SceUInt32)hook_read, (SceUInt32)hook_write);
    // Stay resident with recording off: the hook that did install keeps passing through, and its
    // code must not be unloaded while a call may be inside it. No trace.bin is written.
    recording = 0;
    ksceKernelDeleteThread(th);
    return SCE_KERNEL_START_SUCCESS;
  }

  // Optional, pass-through only; a mismatch just leaves it off (status step 5 records why).
  hook_unit = hook_exfat_observer();
  write_status(5, (SceUInt32)sd2vita_ctx, (SceUInt32)hook_unit, (SceUInt32)exfat_text);

  ksceKernelStartThread(th, 0, NULL);
  return SCE_KERNEL_START_SUCCESS;
}

// Never unloaded: hooks stay pass-through until reboot.
int module_stop(SceSize args, void *argp) {
  return SCE_KERNEL_STOP_CANCEL;
}
