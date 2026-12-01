"""Set or clear IOStaging's config (ur0:data/iostaging.cfg) over VitaShell FTP.

IOStaging (bythos14, archived at github.com/psv-plugins-archive/IOStaging) stages every SD2Vita
transfer through one physically contiguous uncached buffer and splits larger requests into
buffer-sized SD commands. Its config is 3 little-endian u32: sdBufSize, msBufSize, overclockMsif.
Takes effect after a reboot (kernel plugin, loaded at boot).

SAFETY: its ADMA table has 16 descriptors x 64 KiB, so a transfer above 1 MiB would overrun the
table in kernel memory. This tool refuses sizes above 1 MiB or not a multiple of 4 KiB.

  python iostaging_cfg.py --ip <vita-ip> show
  python iostaging_cfg.py --ip <vita-ip> set 512      # SD2Vita staging buffer in KiB (0 = staging off)
  python iostaging_cfg.py --ip <vita-ip> default      # delete the file -> plugin defaults (128 KiB)
"""
import argparse, ftplib, io, struct

PATH = "/ur0:/data/iostaging.cfg"
MAX_KIB = 1024

def connect(ip, port):
    f = ftplib.FTP(timeout=15); f.connect(ip, port); f.login("anonymous", ""); return f

def show(f):
    b = io.BytesIO()
    try:
        f.retrbinary(f"RETR {PATH}", b.write)
    except ftplib.error_perm:
        print("no config file: plugin defaults (SD2Vita staging 128 KiB, memory card staging off)"); return
    d = b.getvalue()
    if len(d) < 12:
        print(f"config is {len(d)} bytes (<12): plugin ignores it and uses defaults"); return
    sd, ms, oc = struct.unpack("<III", d[:12])
    print(f"sdBufSize={sd // 1024} KiB  msBufSize={ms // 1024} KiB  overclockMsif={oc}")

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ip", required=True); ap.add_argument("--port", type=int, default=1337)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("show"); sub.add_parser("default")
    s = sub.add_parser("set"); s.add_argument("kib", type=int)
    a = ap.parse_args()
    if a.cmd == "set" and not (0 <= a.kib <= MAX_KIB and a.kib % 4 == 0):
        raise SystemExit(f"refusing {a.kib} KiB: must be 0..{MAX_KIB} and a multiple of 4 (ADMA table limit)")
    f = connect(a.ip, a.port)
    if a.cmd == "set":
        f.storbinary(f"STOR {PATH}", io.BytesIO(struct.pack("<III", a.kib * 1024, 0, 0)))
    elif a.cmd == "default":
        try:
            f.delete(PATH)
        except ftplib.all_errors:
            pass  # missing, or VitaShell's "226 File deleted" reply that ftplib treats as an error
    show(f)
    f.quit()
    if a.cmd != "show":
        print("-> reboot the Vita for this to take effect")

if __name__ == "__main__":
    main()
