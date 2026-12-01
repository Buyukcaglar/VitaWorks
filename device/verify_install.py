"""Compare an installed app on the Vita with the VPK it came from, byte for byte (over FTP).

  python verify_install.py --ip <vita-ip> ../out/device_vpk/mixed.vpk /ux0:/app/VWBENCH01

Every VPK entry outside sce_sys/ (which the promoter rewrites) must exist with identical content;
also lists the installed folders/files that the VPK does not have.
"""
import argparse, ftplib, hashlib, io, sys, zipfile

def walk(ftp, path, out, dirs):
    ftp.cwd(path)
    lines = []
    ftp.retrlines("LIST", lines.append)
    for l in lines:
        p = l.split(maxsplit=8)
        if len(p) < 9 or p[8] in (".", ".."):
            continue
        full = f"{path}/{p[8]}"
        if l.startswith("d"):
            dirs.append(full)
            walk(ftp, full, out, dirs)
        else:
            out[full] = int(p[4])

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ip", required=True); ap.add_argument("--port", type=int, default=1337)
    ap.add_argument("vpk"); ap.add_argument("app_dir")
    a = ap.parse_args()
    root = a.app_dir.rstrip("/")
    z = zipfile.ZipFile(a.vpk)
    want = {i.filename: i for i in z.infolist() if not i.is_dir() and not i.filename.startswith("sce_sys/")}
    ftp = ftplib.FTP(timeout=120); ftp.connect(a.ip, a.port); ftp.login("anonymous", "")
    have, dirs = {}, []
    walk(ftp, root, have, dirs)
    bad, checked = [], 0
    for name, info in sorted(want.items()):
        remote = f"{root}/{name}"
        if remote not in have:
            bad.append(f"missing {name}"); continue
        if have[remote] != info.file_size:
            bad.append(f"size {name}: {have[remote]} != {info.file_size}"); continue
        b = io.BytesIO()
        ftp.retrbinary(f"RETR {remote}", b.write)
        if hashlib.sha256(b.getvalue()).digest() != hashlib.sha256(z.read(name)).digest():
            bad.append(f"content {name}")
        checked += 1
    ftp.quit()
    extra = [k[len(root) + 1:] for k in have if k[len(root) + 1:] not in want and "/sce_sys/" not in k]
    vpk_dirs = {n.rsplit("/", 1)[0] for n in want if "/" in n}
    print(f"{checked}/{len(want)} files identical, {len(dirs)} folders installed "
          f"({len([d for d in dirs if '/sce_sys' not in d])} outside sce_sys; VPK implies {len(vpk_dirs)} leaf folders)")
    print(f"extra files not in VPK (outside sce_sys): {extra[:10]}{' ...' if len(extra) > 10 else ''}")
    for x in bad[:20]:
        print("BAD", x)
    sys.exit(1 if bad else 0)

if __name__ == "__main__":
    main()
