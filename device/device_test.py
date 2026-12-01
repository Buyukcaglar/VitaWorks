"""End-to-end VPK install timing on a real PS Vita, driven over VitaShell's FTP server.

VitaShell's FTP server has a custom `PROM <path>` command that runs installPackage()
(extract to ux0:data/pkg + promote) and replies only when done, so timing the reply
measures exactly the install path we changed.

On the Vita: open VitaShell, press SELECT to start the FTP server, note IP (port 1337).

  python device_test.py --ip 192.168.1.50 upload            # copy out/device_vpk/*.vpk to ux0:data/vwtest/
  python device_test.py --ip 192.168.1.50 run --label stock # time PROM for every profile
  ...install the patched VitaShell (out/VitaShell.vpk), restart it + FTP...
  python device_test.py --ip 192.168.1.50 run --label fixed
  python device_test.py --ip 192.168.1.50 fetch             # pull vwbench + VitaShell perf logs
  python device_test.py report                              # compare labels

Results are appended to device/results/device_results.csv.
"""
import argparse, csv, ftplib, os, sys, time, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
VPK_DIR = os.path.join(HERE, "..", "out", "device_vpk")
RES_DIR = os.path.join(HERE, "results")
CSV = os.path.join(RES_DIR, "device_results.csv")
REMOTE_DIR = "/ux0:/data/vwtest"
PROFILES = ["big_files", "mixed", "many_small"]

def connect(ip, port, timeout):
    ftp = ftplib.FTP(timeout=timeout)
    ftp.connect(ip, port)
    ftp.login("anonymous", "")  # VitaShell accepts any login
    ftp.set_pasv(True)
    return ftp

def uncompressed_size(vpk):
    with zipfile.ZipFile(vpk) as z:
        return sum(i.file_size for i in z.infolist())

def cmd_upload(a):
    ftp = connect(a.ip, a.port, 120)
    for d in ("/ux0:/data", REMOTE_DIR):
        try: ftp.mkd(d)
        except ftplib.error_perm: pass
    for p in a.profiles:
        local = os.path.join(VPK_DIR, f"{p}.vpk"); remote = f"{REMOTE_DIR}/{p}.vpk"
        try:
            if ftp.size(remote) == os.path.getsize(local):
                print(f"{p}: already uploaded"); continue
        except ftplib.error_perm:
            pass
        t = time.time()
        with open(local, "rb") as f:
            ftp.storbinary(f"STOR {remote}", f, blocksize=256 * 1024)
        print(f"{p}: uploaded {os.path.getsize(local) / 2**20:.1f} MiB in {time.time() - t:.1f}s")
    ftp.quit()

def cmd_run(a):
    os.makedirs(RES_DIR, exist_ok=True)
    new = not os.path.exists(CSV)
    with open(CSV, "a", newline="") as fh:
        w = csv.writer(fh)
        if new:
            w.writerow(["utc", "label", "profile", "run", "seconds", "uncompressed_mib", "mib_per_s", "reply"])
        for p in a.profiles:
            mib = uncompressed_size(os.path.join(VPK_DIR, f"{p}.vpk")) / 2**20
            for r in range(a.repeat):
                ftp = connect(a.ip, a.port, a.timeout)  # fresh control connection per install
                t = time.time()
                try:
                    reply = ftp.sendcmd(f"PROM ux0:data/vwtest/{p}.vpk")
                except ftplib.all_errors as e:
                    reply = f"ERR {e}"
                s = time.time() - t
                try: ftp.quit()
                except ftplib.all_errors: pass
                print(f"[{a.label}] {p} run {r + 1}: {s:7.1f}s  {mib / s:6.2f} MiB/s  ({reply.strip()})")
                w.writerow([time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), a.label, p, r + 1,
                            f"{s:.2f}", f"{mib:.1f}", f"{mib / s:.3f}", reply.strip()])
                fh.flush()

def cmd_fetch(a):
    os.makedirs(RES_DIR, exist_ok=True)
    ftp = connect(a.ip, a.port, 120)
    for remote, name in (("/ux0:/data/vwbench/results.txt", "vwbench_results.txt"),
                         ("/ux0:/data/VitaShell/perf.log", "vitashell_perf.log")):
        try:
            with open(os.path.join(RES_DIR, name), "wb") as f:
                ftp.retrbinary(f"RETR {remote}", f.write)
            print(f"fetched {remote} -> results/{name}")
        except ftplib.error_perm as e:
            os.remove(os.path.join(RES_DIR, name)); print(f"{remote}: {e}")
    ftp.quit()

def cmd_report(a):
    rows = list(csv.DictReader(open(CSV)))
    agg = {}
    for r in rows:
        if r["reply"].startswith("200"):
            agg.setdefault((r["profile"], r["label"]), []).append(float(r["seconds"]))
    labels = sorted({l for _, l in agg})
    print(f"{'profile':<12}" + "".join(f"{l:>18}" for l in labels))
    for p in PROFILES:
        cells = []
        for l in labels:
            v = agg.get((p, l))
            cells.append(f"{min(v):>10.1f}s (n={len(v)})" if v else f"{'-':>18}")
        print(f"{p:<12}" + "".join(cells))

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ip"); ap.add_argument("--port", type=int, default=1337)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name in ("upload", "run"):
        sp = sub.add_parser(name); sp.add_argument("--profiles", nargs="+", default=PROFILES)
        if name == "run":
            sp.add_argument("--label", required=True); sp.add_argument("--repeat", type=int, default=1)
            sp.add_argument("--timeout", type=int, default=3600, help="seconds to wait for one install")
    sub.add_parser("fetch"); sub.add_parser("report")
    a = ap.parse_args()
    if a.cmd != "report" and not a.ip:
        ap.error("--ip is required")
    {"upload": cmd_upload, "run": cmd_run, "fetch": cmd_fetch, "report": cmd_report}[a.cmd](a)

if __name__ == "__main__":
    main()
