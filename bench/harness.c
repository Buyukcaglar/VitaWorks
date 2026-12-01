/* VPK-install I/O harness: drives VitaShell's real archive.c through the same
 * sequence of calls as install_thread() in package_installer.c and reports,
 * per phase, wall/CPU time and every sceIo* call made (see shim/iostats.h).
 * Usage: VW_ROOT=<dir> harness <vpk path, e.g. ux0:test.vpk> [label] */
#define _GNU_SOURCE
#include "main.h"
#include "archive.h"
#include "iostats.h"
#include <time.h>

static double now(clockid_t c) { struct timespec t; clock_gettime(c, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static double w0, c0;
static const char *label = "";
static void phase_begin(void) { io_reset(); w0 = now(CLOCK_MONOTONIC); c0 = now(CLOCK_PROCESS_CPUTIME_ID); }
static void phase_end(const char *name) {
  printf("{\"label\":\"%s\",\"phase\":\"%s\",\"wall_ms\":%.2f,\"cpu_ms\":%.2f,"
         "\"opens\":%lu,\"reads\":%lu,\"read_bytes\":%lu,\"writes\":%lu,\"write_bytes\":%lu,"
         "\"seeks\":%lu,\"seeks_moved\":%lu,\"mkdirs\":%lu}\n",
         label, name, (now(CLOCK_MONOTONIC) - w0) * 1e3, (now(CLOCK_PROCESS_CPUTIME_ID) - c0) * 1e3,
         g_io.opens, g_io.reads, g_io.read_bytes, g_io.writes, g_io.write_bytes,
         g_io.seeks, g_io.seeks_moved, g_io.mkdirs);
  fflush(stdout);
}

/* Progress trace: (cpu time, bytes done) so the "speed" the user sees can be plotted. */
static FILE *trace;
static void SetProgress(uint64_t v, uint64_t max) {
  static uint64_t last; if (trace && v - last >= 64 * 1024) { fprintf(trace, "%.4f %lu\n", now(CLOCK_PROCESS_CPUTIME_ID) - c0, v); last = v; }
}
/* VW_CANCEL_AT=<bytes>: simulate the user pressing cancel once that much was extracted. */
static uint64_t *g_value, g_cancel_at;
static int cancelHandler(void) { return g_cancel_at && g_value && *g_value >= g_cancel_at; }

int archiveOpenForInstall(const char *file) __attribute__((weak));

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: harness <vpk> [label] [trace.txt]\n"); return 2; }
  const char *file = argv[1];
  if (argc > 2) label = argv[2];
  if (argc > 3) trace = fopen(argv[3], "w");
  char path[MAX_PATH_LENGTH];
  int res;

  /* VW_OPEN_INSTALL=1: open the way the installer does since the single-pass change
   * (listing + unsafe-fself check together); weak so older trees still link. */
  phase_begin(); archiveClearPassword();
  res = (getenv("VW_OPEN_INSTALL") && archiveOpenForInstall) ? archiveOpenForInstall(file) : archiveOpen(file);
  phase_end("archiveOpen");
  if (res < 0) { fprintf(stderr, "archiveOpen failed %d\n", res); return 1; }

  snprintf(path, sizeof(path), "%s/sce_sys/param.sfo", file);
  if (archiveFileGetstat(path, NULL) < 0) { fprintf(stderr, "no param.sfo\n"); return 1; }

  phase_begin(); int unsafe = archiveCheckFilesForUnsafeFself(); phase_end("checkUnsafeFself");

  /* VW_SUB=<path inside archive>: extract only that folder or file (browser copy/paste path). */
  const char *sub = getenv("VW_SUB");
  char src_path[MAX_PATH_LENGTH]; strcpy(src_path, file); addEndSlash(src_path);
  if (sub && *sub) strcat(src_path, sub);
  if (getenv("VW_CANCEL_AT")) g_cancel_at = strtoull(getenv("VW_CANCEL_AT"), NULL, 0);
  uint64_t size = 0; uint32_t folders = 0, files = 0;
  phase_begin(); getArchivePathInfo(src_path, &size, &folders, &files, NULL); phase_end("getPathInfo");

  sceIoMkdir("ux0:data", 0777);
  uint64_t value = 0;
  FileProcessParam param = { &value, size + folders * DIRECTORY_SIZE, SetProgress, cancelHandler };
  g_value = &value;
  /* A single file goes to a file path, a folder to a folder path (as io_process.c does). */
  const char *dst = (sub && *sub && src_path[strlen(src_path) - 1] != '/') ? "ux0:data/pkg/single.out" : "ux0:data/pkg/";
  if (dst[strlen(dst) - 1] != '/') sceIoMkdir("ux0:data/pkg", 0777);
  phase_begin(); res = extractArchivePath(src_path, dst, &param); phase_end("extract");
  fprintf(stderr, "[%s] extract result=%d progress=%lu/%lu\n", label, res, value, param.max);
  if (res <= 0) return 3;

  phase_begin(); archiveClose(); phase_end("archiveClose");
  fprintf(stderr, "[%s] unsafe=%d files=%u folders=%u bytes=%lu\n", label, unsafe, files, folders, size);
  if (trace) fclose(trace);
  return 0;
}
