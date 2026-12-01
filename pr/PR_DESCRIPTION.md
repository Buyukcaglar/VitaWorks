# Faster VPK installs: single-pass archive extraction + background writer

## Problem

Installing a VPK with many files is extremely slow: the progress dialog drops to ~100–200 KB/s.
`extractArchivePath()` extracted a folder by calling `extractArchiveFile()` per file. Each call
re-opened the archive, which makes libarchive re-read the whole zip central directory, and then walked
the entries from the first one until it found the requested name. So file *k* cost *k* header reads and
seeks, and an install was **O(files²)** in memory card reads. On a host harness, a 2,503-file VPK
(18.7 MiB) read **23.7 GB** from storage. After this change it reads 18.9 MB.

## Changes

1. **Single pass** (`e496fac`): create the directory tree, mark each file node with its destination,
   then open the archive once and stream every entry in archive order. The same node lookup is used, so
   case-insensitive matching and "first duplicate wins" are unchanged. Files the pass doesn't reach fall
   back to the old per-file path. Progress, cancel and error returns are unchanged.
2. **Writer thread** (`f669c8e`): open/write/close happen on a second thread from a small queue, with 4
   rotating `TRANSFER_SIZE` buffers, so inflate overlaps card writes and file creation. Error and cancel
   semantics are preserved, with a synchronous fallback if the thread can't be created.

This covers every caller: the VPK installer, FTP `PROM`, the network updater, and copy out of an archive.

## Results on a PS Vita (SD2Vita, SanDisk 1 TB microSD, exFAT 64 KiB clusters)

Installs triggered over FTP `PROM`, total time:

| VPK | before | after |
|---|---|---|
| 605 files, 126 MiB | 565.8 s | 33.7 s |
| 2,503 files, 40 MiB | not finished after 671 s | 107.8 s |
| 9 files, 194 MiB | 31.6 s | 26.4 s |

The many-file case is now bound by the card's cost of creating each file (~37 ms on this card). The big-file
case is close to the card's own limit for reading the zip and writing the output on the same card.

## Testing

- A host harness compiles this `archive.c` against an instrumented `sceIo*` layer, using the same libarchive (3.8.11) as VitaSDK.
  Every extracted tree is verified byte-for-byte against the zip.
- 14 differential tests compare old and new behaviour:
  - subfolder and single-file extraction
  - mixed-case and duplicate names, explicit and empty directory entries, `./` prefixes
  - stored entries and zero-length files
  - a corrupt entry, and injected write errors (same error codes, no partial files)
  - cancel, including under simulated card latency
- ThreadSanitizer is clean for a full extract, cancel, and write-error runs.
- Builds with the current VitaSDK (GCC 15.2) and was installed and run on hardware.

🤖 Generated with [Claude Code](https://claude.com/claude-code)
