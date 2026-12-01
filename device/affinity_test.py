"""Thread-placement experiment for VitaShell's extraction writer thread (debug build only).

For each configuration, writes the CPU-mask files that the PERF_LOG build of VitaShell reads
(ux0:data/VitaShell/writer_affinity.txt, producer_affinity.txt), then times big_files installs
via device_test.py. Per-thread CPU time and cores end up in ux0:data/VitaShell/perf.log.

  python affinity_test.py --ip <vita-ip> [--repeat 2] [--profile big_files]
"""
import argparse, ftplib, io, subprocess, sys, os

HERE = os.path.dirname(os.path.abspath(__file__))
CONFIGS = [  # label, producer mask, writer mask (hex; "" = default affinity)
    ("default", "", ""),
    ("prod0-writer1", "10000", "20000"),
    ("prod0-writer2", "10000", "40000"),
    ("prod0-writer0", "10000", "10000"),  # same core on purpose: the contention control
]

def put_mask(ftp, name, value):
    path = f"/ux0:/data/VitaShell/{name}"
    if value:
        ftp.storbinary(f"STOR {path}", io.BytesIO(value.encode()))
    else:
        try:
            ftp.delete(path)
        except ftplib.all_errors:
            pass  # missing already, or VitaShell's "226 File deleted" reply that ftplib rejects

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ip", required=True); ap.add_argument("--port", type=int, default=1337)
    ap.add_argument("--repeat", type=int, default=2); ap.add_argument("--profile", default="big_files")
    a = ap.parse_args()
    for label, prod, writer in CONFIGS:
        ftp = ftplib.FTP(timeout=30); ftp.connect(a.ip, a.port); ftp.login("anonymous", "")
        try:
            ftp.mkd("/ux0:/data/VitaShell")
        except ftplib.all_errors:
            pass
        put_mask(ftp, "producer_affinity.txt", prod)
        put_mask(ftp, "writer_affinity.txt", writer)
        ftp.quit()
        print(f"--- {label}: producer={prod or 'default'} writer={writer or 'default'}", flush=True)
        subprocess.run([sys.executable, os.path.join(HERE, "device_test.py"), "--ip", a.ip, "--port", str(a.port),
                        "run", "--label", f"affinity-{label}", "--repeat", str(a.repeat), "--profiles", a.profile],
                       check=True)
    # leave defaults in place afterwards
    ftp = ftplib.FTP(timeout=30); ftp.connect(a.ip, a.port); ftp.login("anonymous", "")
    put_mask(ftp, "producer_affinity.txt", ""); put_mask(ftp, "writer_affinity.txt", "")
    ftp.quit()

if __name__ == "__main__":
    main()
