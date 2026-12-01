# VitaWorks: PS Vita storage performance

VitaWorks finds and fixes the causes of slow storage I/O on the PS Vita, starting with VitaShell's VPK
installs, which were reported to drop as low as ~140 KB/s. It is a research project: every change was
measured on a real console, and every claim below comes with the numbers and the tools that produced it.

**Result:** VPK installs that took 10 minutes or more now take well under a minute, with the installed
files byte-for-byte identical.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/install-time-overall-dark.svg">
  <img alt="VPK install time, stock VitaShell 2.02 vs VitaWorks: mixed 565.8 s vs 33.5 s; many_small did not finish in 671 s vs 40.1 s; big_files 31.6 s vs 21.8 s" src="docs/install-time-overall-light.svg">
</picture>

| Test package | Stock VitaShell 2.02 | VitaWorks | Gain |
|---|---|---|---|
| mixed: 605 files, 41 MB | 565.8 s | 33.5 s (mean of 2) | 17× faster |
| many_small: 2,503 files in 361 folders, 20 MB | not finished after 671 s | 40.1 s (mean of 2) | more than 16× faster |
| big_files: 9 files, 61 MB | 31.6 s | 21.8 s (mean of 3) | 31% less |

"VitaWorks" here is the VitaShell fork, the vwmkdir kernel plugin and the IOStaging buffer at 512 KiB,
together. Each part's share:

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/many-small-steps-dark.svg">
  <img alt="many_small install time step by step: stock did not finish in 671 s; one-pass extract 104.9 s; plus writer thread 107.8 s; plus fast exFAT mkdir 41.7 s; plus 50 ms promote poll 40.1 s" src="docs/many-small-steps-light.svg">
</picture>

| Change | Where | Effect |
|---|---|---|
| One-pass archive extraction (the O(files²) fix) | [VitaShell fork](https://github.com/Buyukcaglar/VitaShell) | mixed 565.8 → 36.2 s; many_small from unfinished to 104.9 s |
| Writer thread | VitaShell fork | extract phase −21% big_files, −9% mixed, −2% many_small |
| IOStaging buffer 128 → 512 KiB (config only) | [IOStaging](https://github.com/psv-plugins-archive/IOStaging) by bythos14 | card read 19.5 → 20.0 MiB/s, write 15.3 → 16.8 MiB/s |
| Fast exFAT folder creation | [vwmkdir](https://github.com/Buyukcaglar/vwmkdir) | mkdir 158 → 13 ms; many_small ~101.6 → ~41.7 s |
| One-pass extended-permissions check | VitaShell fork | half the reading before extraction on file-browser installs (≈1 s) |
| 50 ms promote polling | VitaShell fork | 0.2–0.8 s less on every install |

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/sd2vita-staging-dark.svg">
  <img alt="SD2Vita throughput by IOStaging buffer: read 19.5 to 20.0 MiB/s, write 15.3 to 16.8 MiB/s" src="docs/sd2vita-staging-light.svg">
</picture>

All measurements: PS Vita on firmware 3.74 (HENkaku Ensō, taiHEN), SanDisk 1 TB microSD in an SD2Vita,
exFAT with 64 KiB clusters. The same install varies by 8–10 s from run to run on this card, so single
runs are marked as such.

## Repositories

| Repository | What it is |
|---|---|
| [VitaWorks](https://github.com/Buyukcaglar/VitaWorks) (this one) | Research: analysis, test harnesses, benchmarks, kernel tracing tools, device test scripts and the findings below |
| [VitaShell](https://github.com/Buyukcaglar/VitaShell) (fork, branch `perf/vpk-install`) | The VitaShell changes; details in its `PERFORMANCE.md` |
| [vwmkdir](https://github.com/Buyukcaglar/vwmkdir) | Kernel plugin: fast exFAT mkdir for firmware 3.74 |
| [vwagent](https://github.com/Buyukcaglar/vwagent) | Remote test agent: drives a Vita from the PC (FTP, buttons, touch, screenshots, reboot) so device tests run unattended |

Local layout: the VitaShell fork, vwmkdir and vwagent are checked out as sibling folders inside the
VitaWorks folder (`VitaShell/`, `vwmkdir/`, `vwagent/`), each its own git repository, ignored by this one.

## Layout

| Path | What |
|---|---|
| `bench/` | PC test harness: compiles VitaShell's real `archive.c` against an instrumented `sceIo*` shim (`run_bench.sh`, `run_edge.sh`, `tsan.sh`, `single_pass_test.sh`) |
| `device/vwbench/` | On-device app "VW I/O Bench": storage and inflate micro-benchmarks, kernel-module loader for the tests, and the base app for device test VPKs |
| `device/vwtrace/` | Trace-only kernel module: records every SD2Vita sector command |
| `device/vwdump/` | Read-only kernel module: copies loaded kernel modules' code for analysis |
| `device/vwrcache/` | Read-ahead cache kernel module (experiment, rejected: no install gain) |
| `device/*.py` | PC-side device tests: install timing over FTP `PROM`, install verification, test-build A/B runs, IOStaging config, backups |
| `re/` | Analysis scripts: module imports/exports, NID database (from vita-headers), Thumb disassembler (Capstone) |
| `patches/perf-log.patch` | Debug-only: per-phase install timings in VitaShell (`ux0:data/VitaShell/perf.log`) |
| `tools/` | WSL setup, build scripts, `charts.py` (the charts in these READMEs) |
| `docs/` | Chart images (light and dark) |

Not in the public repository: raw device results, Sony module dumps and screenshots (copyrighted or
personal), build outputs and the console's save-data backup.

## Root cause (VPK install)

`extractArchivePath()` extracted a folder by calling `extractArchiveFile()` once per file.
Each of those calls `archiveFileOpen()`, which:

1. opens the archive again with `archive_read_new()` and bids every format,
2. re-reads the whole zip central directory (libarchive's seekable zip reader), then
3. calls `archive_read_next_header()` from the **first** entry until it reaches the requested name.
   Each skipped header that falls outside the buffer costs a seek plus a fresh 128 KiB `sceIoRead`.

So installing file *k* re-reads roughly everything before it. An install is **O(files²)** in memory-card
reads. The on-screen "KB/s" counts bytes *written* per second, so it collapses for VPKs with many
files. Large-file VPKs are unaffected, which matches the reports.

## Fix

`VitaShell/archive.c`: single-pass extraction.

1. Walk the in-memory node tree: create directories and record each file's destination
   (same progress accounting as before).
2. Open the archive **once** and stream all entries in archive order, writing every one that is marked.
   The node lookup is the same one used before, so case-insensitive matching and "first duplicate wins"
   are unchanged.
3. Anything not reached falls back to the old per-file path, so odd archives behave as before.

This covers every caller: the VPK installer, the FTP `PROM` command, the network updater, and copy/paste out of an archive.

## Host results (`bench/run_bench.sh`, libarchive 3.8.11 = VitaSDK's version)

Extract phase only. Bytes read from storage and `sceIoRead` calls are device-independent counts.

| VPK | files | variant | MiB read | sceIoRead calls | seeks | host CPU |
|---|---|---|---|---|---|---|
| many_small (18.7 MiB zip, 40 MiB out) | 2,503 | baseline | **23,666** | 193,273 | 371,354 | 19.3 s |
| | | fixed | **18.9** | 153 | 6 | 0.37 s |
| mixed (39 MiB zip, 126 MiB out) | 605 | baseline | 6,498 | 52,935 | 104,104 | 2.5 s |
| | | fixed | 39.2 | 315 | 6 | 0.63 s |
| big_files (56 MiB zip, 194 MiB out) | 9 | baseline | 60.2 | 499 | 96 | 0.81 s |
| | | fixed | 56.0 | 451 | 6 | 0.88 s |

Baseline reads about 23 GB from the card to install an 18.7 MiB VPK. Even at an optimistic
~40 MB/s card read speed that is around 10 minutes of pure reading for 40 MB of output, the same order
as the reported ~100 KB/s. The fixed version reads each byte of the archive about once.

Correctness: every run is verified byte-for-byte against the zip (`bench/verify.py`), and
`bench/run_edge.sh` runs 14 differential baseline-vs-fixed cases, all passing:
- full, subfolder, nested-subfolder and single-file extraction
- mixed-case names and duplicate names, explicit and empty directory entries, `./` prefixes
- stored entries and zero-length files, a UTF-8 flagged name
- a corrupt entry (same error code, no partial file left)
- cancel at two points, and under a simulated card-latency model (no truncated files left)
- injected write errors on the 50th and 1500th `sceIoWrite` (same error code, no truncated files)

`bench/tsan.sh` runs the writer-thread version under ThreadSanitizer (full extract, cancel and write
errors): clean. `bench/single_pass_test.sh` checks the one-pass extended-permissions check against the
original two passes on 13 packages, including damaged ones: identical verdicts, listings and files.

## How to run

Set the Vita's address once for all scripts: `export VWA_HOST=<vita-ip>`, or put it in
`vwagent/host/.vwa_host` (ignored by git).

All builds run in WSL (Ubuntu 24.04, no sudo). Launch from **PowerShell** so paths aren't rewritten:

```powershell
wsl -d Ubuntu-24.04 -- bash /mnt/c/Projects/VitaWorks/tools/setup_wsl.sh        # once: libarchive 3.8.11 + VitaSDK in ~
wsl -d Ubuntu-24.04 -- bash /mnt/c/Projects/VitaWorks/bench/run_bench.sh        # host benchmark, baseline vs fixed
wsl -d Ubuntu-24.04 -- bash /mnt/c/Projects/VitaWorks/bench/run_edge.sh         # differential edge-case tests
wsl -d Ubuntu-24.04 -- bash /mnt/c/Projects/VitaWorks/tools/build_vitashell.sh  # out/VitaShell.vpk (fixed)
wsl -d Ubuntu-24.04 -- bash /mnt/c/Projects/VitaWorks/tools/build_vitashell.sh /mnt/c/Projects/VitaWorks/upstream/VitaShell VitaShell-baseline
wsl -d Ubuntu-24.04 -- env PERF=1 bash /mnt/c/Projects/VitaWorks/tools/build_vitashell.sh /mnt/c/Projects/VitaWorks/VitaShell VitaShell-perflog
wsl -d Ubuntu-24.04 -- bash /mnt/c/Projects/VitaWorks/tools/build_vwbench.sh    # out/vwbench.vpk
python bench/mkvpk.py --base out/vwbench.vpk out/device_vpk                     # installable device test VPKs
wsl -d Ubuntu-24.04 -- bash /mnt/c/Projects/VitaWorks/bench/single_pass_test.sh # one-pass permissions check vs two passes
python tools/charts.py                                                          # regenerate the README charts
```

With [vwagent](https://github.com/Buyukcaglar/vwagent) installed on the Vita, device tests run without
anyone at the console. For example, `python device/vw_install_test.py out/<test-build>.vpk --label <name>`
installs a test build of VitaShell next to the everyday one (title `VWSHELL01`), opens it, starts its FTP
server, times `many_small` and `mixed` installs, checks the first one byte-for-byte, fetches the
per-phase timings and restores everything.

## On-device test (needs a Vita running VitaShell with FTP on: press SELECT, note IP, port 1337)

1. Install `out/VitaShell-baseline.vpk` (or keep stock VitaShell) and start FTP.
2. `python device/device_test.py --ip <vita-ip> upload`
3. `python device/device_test.py --ip <vita-ip> run --label stock`
4. Install `out/VitaShell-VW.vpk` (the fix plus phase timings, built with
   `TITLEID=VWSHELL01 APPNAME="VitaShell VW" PERF=1`) from VitaShell. It installs **next to** stock VitaShell.
   A build that keeps the `VITASHELL` ID can't be installed from the running VitaShell
   (error 0x80101114). The official updater gets around that with a separate `VSUPDATER` app.
   Open "VitaShell VW" from LiveArea and start FTP.
5. `python device/device_test.py --ip <vita-ip> run --label fixed`
6. Install and launch `out/vwbench.vpk` once (it exits by itself when finished), then
   `python device/device_test.py --ip <vita-ip> fetch` and `python device/device_test.py report`.

The test VPKs install as app `VWBENCH01` ("VW I/O Bench"). Delete it afterwards from LiveArea.

## Device results (2026-11-30, real Vita, installs started over FTP `PROM`)

| VPK | stock VitaShell 2.02 | fixed (VitaShell VW) |
|---|---|---|
| big_files (9 files, 194 MiB) | 31.6 s | 35.4 s |
| mixed (605 files, 126 MiB) | 565.8 s | **36.2 s** (open 1.8 s, extract 30.2 s, promote 4.0 s) |
| many_small (2,503 files, 40 MiB) | not finished at 671 s (FTP connection dropped) | **104.9 s** (open 1.4 s, extract 94.2 s, promote 9.0 s) |

`vwbench` on the same Vita (ARM 444 MHz):

- **Sequential I/O:** write about 15 MiB/s, read about 19 MiB/s. Both level off from 128 KiB blocks upward,
  and 16 KiB blocks are 3.6× slower to write. VitaShell's 128 KiB `TRANSFER_SIZE` is already at the plateau.
- **File create + close:** 40 ms for an empty file, 68–75 ms with 4–32 KiB of data (400 files in one folder).
  `mkdir` takes about 200 ms. Removing a file takes about 14 ms.
- **zlib inflate:** 19.6 MiB/s of output, the CPU ceiling for deflated entries.

### Writer thread (v2): overlaps decompression with card writes

Extract phase on the device, v2 against the single-pass fix (v1):

| VPK | v1 extract | v2 extract |
|---|---|---|
| big_files | (not logged; stock estimated at ~27.5 s) | 21.3 / 22.1 s, **about −21% vs stock** |
| mixed | 30.2 s | 27.5 s (−9%) |
| many_small | 94.2 s | 91.9 s (−2%, within noise) |

The gain is real but well short of the ~2× the simple model predicted. big_files extracts at 8.9 MiB/s,
far below both the card write speed (15 MiB/s) and inflate (19.6 MiB/s). So either the threads don't
truly run in parallel, or card I/O is using CPU time. That's unverified.

**Thread placement experiment (debug build v3, big_files extract, 2 runs each):**

| extract thread / writer thread | extract time | extract thread CPU | writer CPU |
|---|---|---|---|
| default / default (the scheduler chose cores 0/2 and 2/2) | 21.4, 21.1 s | 9.6 s | 5.0 s |
| core 0 / core 1 | 21.5, 21.1 s | 9.6 s | 5.0 s |
| core 0 / core 2 | 21.7, 21.1 s | 9.6 s | 5.0 s |
| core 0 / core 0 (control) | 30.9, 30.5 s | 9.5 s | 5.0 s |

The threads already overlap with default affinity, so pinning gains nothing and no code change is needed.
The limit is the card. Reading the zip and writing the output both go to the same SD card, and at the
measured 19 MiB/s read and 15 MiB/s write that alone takes 16.0 s, against 21.3 s actual (the card is busy 75% of the time). The
extract thread is only 46% busy on the CPU. At most ~5 s (~25%) is left for big files, unless the card itself gets faster.

Note: promote time includes deleting the previously installed copy of the app. big_files promote took
19.0 s when replacing the 2,503-file many_small install, and 4.0 s otherwise. Compare runs only with the same previous state.

## Next candidates (from the device numbers)

- ~~`archiveOpen()` and `archiveCheckFilesForUnsafeFself()` each read the whole archive once before
  extraction starts.~~ Done on 2026-12-01: one pass for file-browser installs (see below).
- `TRANSFER_SIZE` (128 KiB) for copy/extract writes: `vwbench` measures card throughput by block size.
  Raise it only if the device shows a real gain.
- Large deflated files are CPU-bound by zlib inflate on the Cortex-A9. `vwbench` reports the inflate ceiling.

## SD2Vita driver layer (2026-11-30)

The stack on this Vita (firmware 3.74 + enso):
- **YAMT** (`ur0:tai/yamt.skprx`, loaded from enso's `boot_config.txt`, `yamt.cfg` = `4112`): only mounts the card on `ux0:`.
- **Sony SceSdif**: the SD host controller driver that talks to the card.
- **IOStaging** (`ur0:tai/iostaging.skprx`, by bythos14, source archived at
  [psv-plugins-archive/IOStaging](https://github.com/psv-plugins-archive/IOStaging)): hooks SceSdif for the SD2Vita only.
  - Bounces every transfer through one physically contiguous, uncached buffer, avoiding cache maintenance on the caller's buffer.
  - Splits larger requests into buffer-sized SD commands.
  - Sends ACMD23 (pre-erase) before every multi-block write.
  - Config: `ur0:data/iostaging.cfg`, 3 little-endian u32: `sdBufSize`, `msBufSize`, `overclockMsif`. Read at boot.
  - **Do not set `sdBufSize` above 1 MiB.** Its ADMA table has 16 descriptors × 64 KiB, so a larger transfer overruns kernel memory.
    `device/iostaging_cfg.py` refuses larger sizes.

`vwbench`, SanDisk 1 TB microSD (exFAT, 64 KiB clusters), one reboot per configuration:

| IOStaging SD buffer | read, ≥512 KiB blocks | write, ≥512 KiB blocks | write, 128 KiB blocks | writer CPU |
|---|---|---|---|---|
| off | 15.0–15.1 MiB/s | 16.1–16.6 MiB/s | 14.6 | 14–16% |
| 128 KiB (default) | 19.5 MiB/s | 15.1–15.3 MiB/s | 15.0 | 4% |
| 512 KiB | 20.0–20.1 MiB/s | 16.7–16.9 MiB/s | 14.2 | 4% |
| 1 MiB | 20.0–20.1 MiB/s | 16.6–17.0 MiB/s | 14.6 | 4% |

- **IOStaging's value is on reads** (+29% vs off), from skipping the cache maintenance.
- **Its default 128 KiB command split costs about 8% on large writes.** 512 KiB recovers that and adds ~3% on reads.
  1 MiB gives nothing more.
- **The write gain only appears when the app writes in chunks of 256 KiB or more.** VitaShell's 128 KiB
  `TRANSFER_SIZE` writes see ~14–15 MiB/s in every configuration.
- **Per-file costs don't change with IOStaging:** create 38 ms empty / ~70 ms with data, `mkdir` ~200 ms, remove ~14 ms.
  They come from the exFAT driver's synchronous metadata writes plus the card's small-write latency.
- **Card writes in a background thread use ~4% CPU with staging** (14–16% without). Decompression and writes overlap fully.

### Tried and rejected: 1 MiB write chunks in VitaShell (2026-11-30)

`vwbench` shows 1 MiB writes beating 128 KiB writes with IOStaging at 512 KiB. So the writer thread and `copyFile` were changed to write 1 MiB chunks.
A/B on the same boot, IOStaging 512 KiB, 3 runs each, extract phase from the perf log:

| extract | v2 (128 KiB writes) | 1 MiB writes |
|---|---|---|
| big_files | 16.5–17.0 s | 23.0–23.3 s |
| mixed | 20.7–20.9 s | 21.9–28.7 s |

Inflate CPU time was unchanged (9.5 vs 9.7 s). The extra ~6 s was the producer waiting on card reads.
During an install, VitaShell reads the VPK from the same card it writes to. A 1 MiB write holds the card for ~60 ms, and every queued read waits behind it.
`vwbench` measures writes in isolation, so it can't show this. **Reverted**; v2 stays at 128 KiB. `copyFile` also reads and writes the same card and is likely affected the same way, so it was reverted too.

The IOStaging change alone (128 → 512 KiB, no code change) took the v2 big_files install from 26.4 s to 20.8–23.4 s total, and mixed from 33.7 s to 26.9–29.1 s.

The everyday VitaShell (`VITASHELL`) on the test Vita is built from the fork's `perf/vpk-install` branch
with `AUTHOR='by TheFloW (I/O Opt.)' tools/build_vitashell.sh`, which only changes the author line on its
LiveArea card.

## Kernel trace of SD2Vita commands per file operation (2026-11-30)

`device/vwtrace` is a trace-only kernel module. It hooks SceSdif's SD sector read/write exports, the same two IOStaging hooks,
and records every command's sector, count and duration, passing each one through unchanged.
It is loaded at runtime by `vwbench` in trace mode (flag file `ux0:data/vwbench/trace_mode`), never from a taiHEN config,
and stays pass-through until reboot. `vwbench` logs its own file operations on the same clock.
`device/trace_report.py results/trace.bin results/trace_ops.csv` attributes every card command to the operation that caused it.

The run below used IOStaging at 512 KiB, a fresh folder with ≤ 80 files, 2,381 commands, none dropped, and no background traffic while idle:

| operation | op time | card commands |
|---|---|---|
| create empty file (open+close) | 3.2 ms | ~1.2 one-sector writes, 0.2 reads |
| create 4 KiB file | ~7 ms | open 1 write, data 1×8-sector write, close 2 writes |
| create 256 KiB file | ~27 ms | data 2×128-sector writes at ~6.5 ms each |
| **mkdir** | **158 ms** | **130 one-sector writes** (+ ~21 one-sector reads) |
| read 4 KiB file | 2.8 ms | **8 one-sector reads** (0.3 ms each) |
| remove file | 2.8 ms | ~1.8 writes, 0.7 reads |
| rmdir | 4.7 ms | ~2 writes, ~6 reads |

- **The card is fast at small I/O**: ~1.1 ms per one-sector write, ~0.3 ms per one-sector read.
- **mkdir zeroes the new folder's cluster one sector at a time**: 128 × 1.1 ms for 64 KiB clusters. The cost scales with cluster size.
- **This dominates folder-heavy VPKs.** many_small has 361 folders × ~158 ms ≈ 57 s of its ~94 s extraction.
  Its 2,500 files at ~8 ms each are only ~20 s. The earlier "~37 ms per file" was mostly mkdir.
- **The earlier `vwbench` small-file test (38–70 ms per file) used one folder holding 400 files.** In a folder with ≤ 80 files, creating a file costs 3–7 ms,
  so creation cost likely grows with folder size. Not yet measured.
- **Small file reads are issued one sector at a time** (8 commands for 4 KiB).

## exFAT mkdir: driver analysis and patch (firmware 3.74)

**Analysis** (`re/`, dumps in `device/results/dump/`). `vwdump.skprx` copied the loaded code of SceExfatfs, SceSdstor and SceIofilemgr, read-only.
SceExfatfs on 3.74 has module NID `0x062E807B` and its text loads at `0x00CC0000`. Analysis scripts: `re/vitamod.py` (imports), `re/nids.py` (vita-headers NID db), `re/thumbdis.py` (capstone).
- All device writes go through `sub_1315C(fs, -, lba64, size_bytes, buf)`, which calls `ksceVopPwrite` and accepts any multiple of 512 bytes.
- `sub_14700(cluster, idx, fs, buf)` writes one cache unit (`fs+0x420`, 512 B) at
  `fs+0xC + u16(fs+0x10) + (cluster-2)*spc(fs+0xC0) + idx*(unit >> fs+0xB8)`.
- `sub_86D8` is mkdir. It zeroes the unit buffer, writes unit 0 (`+0x8938`), then loops over units 1..n-1 (`+0x89F4..+0x8A1C`, call at `+0x8A14`) with the same zero buffer.
  With 64 KiB clusters that is 127 one-sector writes.

**Device check, pass-through only.** A `vwtrace` observer on `sub_14700` ran 10 mkdirs, 1280 calls:
- predicted sector = actual sector written **1280/1280**, and the predicted size matched every time;
- return addresses: `+0x893D` ×10 (unit 0) and `+0x8A19` ×1270 (the loop), nothing else;
- every cluster showed units 0..127.

**Patch.** `vwmkdir`: a runtime-loaded kernel module, never in a taiHEN config.
It hooks `sub_14700` and only acts on calls returning to `+0x8A19` (the loop), on exFAT, with 512 B sectors.
- **idx 1, with the loop's buffer verified all-zero:** writes units 1..n-1 in one `sub_1315C` call from a zero buffer, then records the thread, fs and cluster.
- **Later calls from the same loop:** answered with success and skipped.
- **Anything else:** takes the original path.
- The patch refuses to install unless the module NID and the code bytes at all three sites match.

Test mode: `ux0:data/vwbench/fix_mode` loads the tracer first, then the patch, runs the traced script, and checks every new folder.
Each new folder must list as empty, take a sub-folder plus a 4 KiB file that reads back intact, and remove cleanly.

**Device results** (2026-12-01, IOStaging 512 KiB):
- **Traced test (fix mode).** mkdir went from 158 ms to **13.0 ms**: 1×1-sector + 1×127-sector write, starting at the sector the original loop wrote next.
  All 20 new folders (10 test folders plus 10 subfolders made during the checks) passed the empty/sub-folder/file read-back/remove checks.
  The tracer's own observer correctly stayed off, because the function was already hooked.
- **VitaShell VPK installs.** Same boot setup; the patch was loaded with `ux0:data/vwbench/mkdir_only`, which loads it and exits.

  | install | without patch | with patch |
  |---|---|---|
  | many_small (2,503 files, 361 folders) | 98.0 / 105.1 s | **40.5 / 45.7 / 38.8 s** |
  | mixed (626 files, 13 folders) | 36.7 / 28.7 s | 33.3 / 30.7 s |

- **Integrity** (`device/verify_install.py`, byte-for-byte over FTP, sce_sys excluded). Both installs were made with the patch active:
  - mixed: 604/604 files identical;
  - many_small: 2502/2502 identical, 361 folders, no extra files.

**Loaded at every boot since 2026-12-01.** `ur0:tai/vwmkdir.skprx` is listed in `ur0:tai/config.txt` under `*KERNEL`, after iostaging.
- Previous config: `ur0:tai/config_prevwmkdir.txt` on the Vita, and `backup/tai_2026-12-01/config.txt` on the PC.
- After a reboot, the status file `ux0:data/vwbench/vwmkdir_status.bin` read step 7 (hook installed).
- FTP `MKD` took a median of 15.5 ms, including a ~3.6 ms network round trip, versus ~158 ms before.
- **To undo:** delete the line, or restore the previous config. If the Vita misbehaves at boot, hold L while it starts to skip the plugins.

## Read-ahead cache: tried and rejected (2026-12-01)

`device/vwrcache` is a kernel module that caches SD2Vita reads ahead of the reader (stack-buffer free,
tested on the PC with a stress test, ThreadSanitizer and deliberately broken mutants that the test must
catch). Device A/B, loaded at runtime only, every install verified byte-for-byte:

| Install | Cache off | Cache on |
|---|---|---|
| many_small | 42.3, 47.8 s (mean 45.0) | 42.6, 61.1, 54.0 s (mean 52.6) |
| mixed | 38.9, 30.4 s (mean 34.6) | 36.3, 26.7 s (mean 31.5) |

No measurable gain: an install reads each part of the package once, so a read cache has nothing to
reuse, and the time goes to file and folder creation. Not loaded at boot; kept as a record.

## Promote: Sony's 1-second poll (2026-12-01)

The promote step of every install took a whole number of seconds plus ~40 ms (3.05, 5.05, 13.05 s…),
counted from the request. A probe build of VitaShell hooked `sceKernelDelayThread` as imported by
ScePromoterUtil (the library does not import `sceKernelDelayThreadCB`) and logged every call: the synchronous promote
sleeps exactly 1,000,000 µs between completion checks, starting 10 ms after the request, so every
install waits up to a second after the work is done. Calling the asynchronous promote and polling
`scePromoterUtilityGetState()` every 10 ms does not help (same quantised times): the loop is inside the
library.

The fork now hooks that import during the promote only and turns 1 s waits into 50 ms:

| Promote of the same install | 1 s poll | 50 ms poll |
|---|---|---|
| replacing a 6-file app | 3.05 s | 2.21 s |
| replacing a 605-file app | 5.05 s | 4.53 s |
| replacing a 2,503-file app | 13.05 s | 12.8–12.9 s |

The table also shows where promote time goes: the system deletes the app being replaced, about 4 ms
per file. All test packages install as the same title (`VWBENCH01`), so a promote's time depends on
which package was installed before it; compare runs only with the same previous state.

## One-pass extended-permissions check (2026-12-01)

A file-browser install read the archive twice before extracting: `archiveOpen()` to list it and
`archiveCheckFilesForUnsafeFself()` for the "extended permissions" warning (FTP `PROM` installs skip the
check). The fork's `archiveOpenForInstall()` does both in one pass and falls back to the original two
passes if the combined pass fails.

- PC (`bench/single_pass_test.sh`, 13 packages including deliberately damaged ones): identical verdicts,
  listings and extracted files; reads before extraction 38.4 → 19.2 MB (many_small), 43.4 → 21.7 MB
  (mixed).
- Device: file-browser installs driven with vwagent showed the warning exactly as before (the device
  test packages contain VW Bench's `eboot.bin`, which uses extended permissions, so they warn with both
  versions), and every installed file matched byte-for-byte.

## What is left

- **Reinstalls** spend most of the promote step on the system deleting the old copy of the app
  (about 4 ms per file). Not pursued.
- **Per-file creation** in Sony's exFAT driver (3–7 ms per file in a small folder, growing with folder
  size) now bounds installs with many files.
- **Large files** are bound by the card: reading the package and writing the output on the same card
  set a floor of about 16 s for `big_files`.

## License

GPL-3.0, see [LICENSE](LICENSE). IOStaging, YAMT, VitaShell and the NID database derived from
vita-headers belong to their authors under their own licenses.
