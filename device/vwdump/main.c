/*
 * vwdump.skprx: read-only dump of loaded kernel modules' segments (VitaWorks).
 *
 * For each module in DUMP_MODULES, copies every loaded segment to ux0:data/vwbench/dump/<name>_seg<N>.bin
 * and writes ux0:data/vwbench/dump/info.txt (firmware, module NID, segment addresses and sizes).
 * Installs no hooks and changes nothing: it does its work in module_start and asks to be unloaded
 * right away (SCE_KERNEL_START_NO_RESIDENT).
 */
#include <psp2kern/kernel/modulemgr.h>
#include <psp2kern/kernel/sysmem.h>
#include <psp2kern/io/fcntl.h>
#include <psp2kern/io/stat.h>
#include <taihen.h>
#include <stdio.h>
#include <string.h>

#define OUT_DIR "ux0:data/vwbench/dump"

static const char *DUMP_MODULES[] = {"SceExfatfs", "SceSdstor", "SceIofilemgr", "SceTouch"};

static SceUID info_fd = -1;

// From taihenModuleUtils: taiHEN resolves the firmware-specific GetModuleInfo NID itself, and
// returns < 0 when offset is past the segment's memsz. Used to find each segment's base and size.
int module_get_offset(SceUID pid, SceUID modid, int segidx, size_t offset, uintptr_t *addr);

static SceSize segment_size(SceUID modid, int seg) {
  uintptr_t a;
  SceSize lo = 0, hi = 0x1000000;  // largest accepted offset is memsz
  while (lo < hi) {
    SceSize mid = lo + (hi - lo + 1) / 2;
    if (module_get_offset(KERNEL_PID, modid, seg, mid, &a) >= 0) lo = mid; else hi = mid - 1;
  }
  return lo;
}

static void info(const char *fmt, SceUInt32 a, SceUInt32 b, SceUInt32 c, SceUInt32 d, const char *s) {
  char line[256];
  int len = snprintf(line, sizeof(line), fmt, s ? s : "", a, b, c, d);
  if (info_fd >= 0 && len > 0)
    ksceIoWrite(info_fd, line, len < (int)sizeof(line) ? len : (int)sizeof(line) - 1);
}

static void dump_segment(const char *name, int seg, const void *vaddr, SceSize size) {
  char path[128];
  // Copy into a plain kernel RW block first, so the file write never reads code memory directly.
  SceUID blk = ksceKernelAllocMemBlock("vwdump", SCE_KERNEL_MEMBLOCK_TYPE_KERNEL_RW, (size + 0xFFF) & ~0xFFF, NULL);
  void *buf = NULL;
  if (blk < 0 || ksceKernelGetMemBlockBase(blk, &buf) < 0) {
    info("%s seg%u: alloc failed 0x%08x\n", seg, (SceUInt32)blk, 0, 0, name);
    if (blk >= 0) ksceKernelFreeMemBlock(blk);
    return;
  }
  memcpy(buf, vaddr, size);
  snprintf(path, sizeof(path), OUT_DIR "/%s_seg%d.bin", name, seg);
  SceUID fd = ksceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
  int written = fd < 0 ? fd : ksceIoWrite(fd, buf, size);
  if (fd >= 0) ksceIoClose(fd);
  info("%s seg%u: written %u (0x%08x)\n", seg, (SceUInt32)written, (SceUInt32)written, 0, name);
  ksceKernelFreeMemBlock(blk);
}

int _start(SceSize args, void *argp) __attribute__((weak, alias("module_start")));
int module_start(SceSize args, void *argp) {
  ksceIoMkdir(OUT_DIR, 0777);
  info_fd = ksceIoOpen(OUT_DIR "/info.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);

  SceKernelFwInfo fw = {0};
  fw.size = sizeof(fw);
  int r = ksceKernelGetSystemSwVersion(&fw);
  info("%sfirmware: ret 0x%08x version 0x%08x\n", (SceUInt32)r, (SceUInt32)fw.version, 0, 0, fw.versionString);

  for (unsigned m = 0; m < sizeof(DUMP_MODULES) / sizeof(DUMP_MODULES[0]); m++) {
    const char *name = DUMP_MODULES[m];
    tai_module_info_t ti = {0};
    ti.size = sizeof(ti);
    r = taiGetModuleInfoForKernel(KERNEL_PID, name, &ti);
    if (r < 0) {
      info("%s: taiGetModuleInfoForKernel 0x%08x\n", (SceUInt32)r, 0, 0, 0, name);
      continue;
    }
    info("%s: modid 0x%08x nid 0x%08x\n", (SceUInt32)ti.modid, ti.module_nid, 0, 0, name);
    for (int s = 0; s < 4; s++) {
      uintptr_t base = 0;
      if (module_get_offset(KERNEL_PID, ti.modid, s, 0, &base) < 0 || !base)
        continue;
      SceSize size = segment_size(ti.modid, s);
      info("%s seg%u: vaddr 0x%08x memsz 0x%x\n", s, (SceUInt32)base, size, 0, name);
      if (size)
        dump_segment(name, s, (const void *)base, size);
    }
  }

  if (info_fd >= 0) ksceIoClose(info_fd);
  return SCE_KERNEL_START_NO_RESIDENT;
}

int module_stop(SceSize args, void *argp) {
  return SCE_KERNEL_STOP_SUCCESS;
}
