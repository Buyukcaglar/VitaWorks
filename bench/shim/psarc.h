#pragma once
/* PSARC is not exercised by the VPK path; stubs only. */
int fileListGetPsarcEntries(FileList *list, const char *path, int sort);
int getPsarcPathInfo(const char *path, uint64_t *size, uint32_t *folders, uint32_t *files, int (*handler)(const char *path));
int extractPsarcPath(const char *src, const char *dst, FileProcessParam *param);
int psarcFileGetstat(const char *file, SceIoStat *stat);
int psarcFileOpen(const char *file, int flags, SceMode mode);
int psarcFileRead(SceUID fd, void *data, SceSize size);
int psarcFileClose(SceUID fd);
int psarcClose(void);
int psarcOpen(const char *file);
