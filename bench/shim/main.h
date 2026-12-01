/* Host shim replacing VitaShell's main.h so that VitaShell's real archive.c
 * (and later other I/O files) compile on Linux against an instrumented sceIo layer. */
#ifndef __MAIN_H__
#define __MAIN_H__
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <strings.h>
#include <malloc.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <time.h>
#include <archive.h>
#include <archive_entry.h>
#include <zlib.h>
/* glibc maps st_[acm]time to st_[acm]tim.tv_sec; SceIoStat uses the plain names. */
#undef st_atime
#undef st_ctime
#undef st_mtime
#define DIR_UP ".."

typedef int SceUID;
typedef int64_t SceOff;
typedef int SceMode;
typedef unsigned int SceSize;
typedef struct { unsigned short year, month, day, hour, minute, second; unsigned int microsecond; } SceDateTime;
typedef struct {
  SceMode st_mode; unsigned int st_attr; SceOff st_size;
  SceDateTime st_ctime, st_atime, st_mtime; unsigned int st_private[6];
} SceIoStat;

#define SCE_O_RDONLY 0x0001
#define SCE_O_WRONLY 0x0002
#define SCE_O_RDWR   0x0003
#define SCE_O_APPEND 0x0100
#define SCE_O_CREAT  0x0200
#define SCE_O_TRUNC  0x0400
#define SCE_SEEK_SET 0
#define SCE_SEEK_CUR 1
#define SCE_SEEK_END 2
#define SCE_S_IFDIR  0x1000
#define SCE_S_IFREG  0x2000
#define SCE_S_ISDIR(m) (((m) & 0xF000) == SCE_S_IFDIR)
#define SCE_S_ISREG(m) (((m) & 0xF000) == SCE_S_IFREG)

SceUID sceIoOpen(const char *file, int flags, SceMode mode);
int sceIoClose(SceUID fd);
int sceIoRead(SceUID fd, void *data, SceSize size);
int sceIoWrite(SceUID fd, const void *data, SceSize size);
SceOff sceIoLseek(SceUID fd, SceOff offset, int whence);
int sceIoMkdir(const char *dir, SceMode mode);
int sceIoRemove(const char *file);
int sceIoGetstat(const char *file, SceIoStat *stat);
void sceRtcSetTime_t(SceDateTime *t, time_t v);

/* Threads and semaphores (pthread-backed in sce_shim.c) */
typedef unsigned int SceUInt;
typedef int (*SceKernelThreadEntry)(SceSize args, void *argp);
SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int prio, int stack, SceUInt attr, int cpu, const void *opt);
int sceKernelStartThread(SceUID thid, SceSize arglen, void *argp);
int sceKernelWaitThreadEnd(SceUID thid, int *stat, SceUInt *timeout);
int sceKernelDeleteThread(SceUID thid);
int sceKernelExitDeleteThread(int status);
SceUID sceKernelCreateSema(const char *name, SceUInt attr, int init, int max, void *opt);
int sceKernelWaitSema(SceUID semaid, int signal, SceUInt *timeout);
int sceKernelSignalSema(SceUID semaid, int signal);
int sceKernelDeleteSema(SceUID semaid);
void convertLocalTimeToUtc(SceDateTime *out, SceDateTime *in);

#include "file.h"
#include "vitashell_error.h"
#endif
