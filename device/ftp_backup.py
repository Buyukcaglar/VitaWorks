"""Recursively copy a Vita folder to the PC over VitaShell FTP (read-only on the Vita).

  python ftp_backup.py --ip <vita-ip> /ux0:/user/00/savedata ..\\backup\\savedata_2026-11-30

VitaShell's FTP server ignores LIST's path argument, so we CWD into each folder first.
Prints a file count and total size, then verifies every local file size against the listing.
"""
import argparse, ftplib, os, sys

def listdir(ftp, path):
    ftp.cwd(path)
    lines = []
    ftp.retrlines("LIST", lines.append)
    out = []
    for l in lines:
        parts = l.split(maxsplit=8)  # perms links user group size mon day year name
        if len(parts) < 9 or parts[8] in (".", ".."):
            continue
        out.append((parts[8], l.startswith("d"), int(parts[4])))
    return out

def walk(ftp, remote, local, stats):
    os.makedirs(local, exist_ok=True)
    for name, is_dir, size in listdir(ftp, remote):
        r, l = f"{remote}/{name}", os.path.join(local, name)
        if is_dir:
            walk(ftp, r, l, stats)
        else:
            with open(l, "wb") as fh:
                ftp.retrbinary(f"RETR {r}", fh.write)
            got = os.path.getsize(l)
            stats["files"] += 1; stats["bytes"] += got
            if got != size:
                stats["bad"].append(f"{r}: expected {size}, got {got}")

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ip", required=True); ap.add_argument("--port", type=int, default=1337)
    ap.add_argument("remote"); ap.add_argument("local")
    a = ap.parse_args()
    ftp = ftplib.FTP(timeout=60); ftp.connect(a.ip, a.port); ftp.login("anonymous", "")
    stats = {"files": 0, "bytes": 0, "bad": []}
    walk(ftp, a.remote.rstrip("/"), a.local, stats)
    ftp.quit()
    print(f"{stats['files']} files, {stats['bytes'] / 2**20:.1f} MiB -> {os.path.abspath(a.local)}")
    for b in stats["bad"]:
        print("SIZE MISMATCH", b)
    sys.exit(1 if stats["bad"] else 0)

if __name__ == "__main__":
    main()
