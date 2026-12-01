"""Generate deterministic test VPKs (zip) with different file-count / size profiles.

usage: python mkvpk.py [--base app.vpk] <out_dir> [profile ...]
  --base: copy eboot.bin + sce_sys/ from a real VPK (e.g. out/vwbench.vpk) so the result
          is installable on a real Vita; payload files are added on top.
Profiles model the shapes that matter for install speed:
  many_small  2500 files of 1-32 KiB in nested dirs (ports / emulators with asset trees)
  mixed       sce_sys + 2 MiB eboot + 600 assets (4-256 KiB) + 2 x 24 MiB data files
  big_files   6 x 32 MiB files (video / data packs)
"""
import os, random, struct, sys, zipfile

def blob(rng, n):
    # Semi-compressible content (~2:1 with deflate), cheap to generate.
    words = [rng.randbytes(rng.randint(3, 12)) for _ in range(512)]
    out = bytearray()
    while len(out) < n:
        out += words[rng.randrange(512)]
    return bytes(out[:n])

def param_sfo(title_id):
    # Minimal valid SFO with TITLE_ID only (enough for VitaShell's checks).
    key = b"TITLE_ID\0"; val = title_id.encode() + b"\0"
    key_off, data_off = 0x14 + 0x10, 0x14 + 0x10 + 12
    hdr = struct.pack("<4sIIII", b"\0PSF", 0x101, key_off, data_off, 1)
    ent = struct.pack("<HHIII", 0, 0x0204, len(val), 16, 0)
    return hdr + ent + key.ljust(12, b"\0") + val.ljust(16, b"\0")

def files_for(profile, rng, base=None):
    if base:
        with zipfile.ZipFile(base) as b:
            for i in b.infolist():
                if not i.is_dir():
                    yield i.filename, b.read(i)
        yield "data/filler_eboot.bin", blob(rng, 2 * 1024 * 1024 if profile != "many_small" else 512 * 1024)
    else:
        yield "sce_sys/param.sfo", param_sfo("VWTEST001")
        yield "sce_sys/icon0.png", blob(rng, 12 * 1024)
        yield "eboot.bin", blob(rng, 2 * 1024 * 1024 if profile != "many_small" else 512 * 1024)
    if profile == "many_small":
        for i in range(2500):
            yield f"data/d{i % 40:02d}/s{i // 40 % 8}/f{i:05d}.bin", blob(rng, rng.randint(1024, 32 * 1024))
    elif profile == "mixed":
        for i in range(600):
            yield f"assets/a{i % 12:02d}/f{i:04d}.dat", blob(rng, rng.randint(4 * 1024, 256 * 1024))
        for i in range(2):
            yield f"data/pack{i}.bin", blob(rng, 24 * 1024 * 1024)
    elif profile == "big_files":
        for i in range(6):
            yield f"data/big{i}.bin", blob(rng, 32 * 1024 * 1024)
    else:
        raise SystemExit(f"unknown profile {profile}")

def main():
    args = sys.argv[1:]; base = None
    if args[:1] == ["--base"]:
        base, args = args[1], args[2:]
    out = args[0]; profiles = args[1:] or ["many_small", "mixed", "big_files"]
    os.makedirs(out, exist_ok=True)
    for p in profiles:
        rng = random.Random(p)
        path = os.path.join(out, f"{p}.vpk")
        n = total = 0
        with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
            for name, data in files_for(p, rng, base):
                z.writestr(name, data); n += 1; total += len(data)
        print(f"{path}: {n} files, {total / 2**20:.1f} MiB uncompressed, {os.path.getsize(path) / 2**20:.1f} MiB zip")

if __name__ == "__main__":
    main()
