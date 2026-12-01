"""Time installs with a test VitaShell build installed side by side as VWSHELL01 ("VitaShell VW").

  python vw_install_test.py out/VitaShell-perflog-async.vpk --label async-promote [--repeat 2] [--no-verify]

1. the everyday VitaShell (VITASHELL) installs the test build as VWSHELL01
2. VWSHELL01 is launched with its FTP server and installs many_small and mixed --repeat times each;
   the first many_small install is checked byte-for-byte
3. its perf.log (phase timings, PERF=1 builds) is fetched to results/<label>_perf.log
4. VWBENCH01 (overwritten by the test VPKs) is restored and the everyday VitaShell is reopened
"""
import os, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "vwagent", "host"))
import vwa
from rcache_install_test import IP, PY, VPK, ts, run, port_open, prom


def shell_ftp(a, titleid):
    if titleid in a.running() and port_open(1337):
        return
    a.close()
    a.launch(titleid)
    a.wait_foreground(titleid, 30)
    time.sleep(2)
    a.press("select")      # start FTP; a dialog offers to keep it in the background
    time.sleep(1.5)
    a.press("cross")
    for _ in range(20):
        if port_open(1337):
            print(ts(), titleid, "FTP up"); return
        time.sleep(0.5)
    a.screenshot_png(os.path.join(HERE, "results", "vw_ftp_fail.png"))
    raise RuntimeError(f"{titleid} FTP did not start (screenshot saved)")


def main(argv):
    vpk = argv[0]
    label = argv[argv.index("--label") + 1]
    repeat = int(argv[argv.index("--repeat") + 1]) if "--repeat" in argv else 2
    verify = "--no-verify" not in argv
    a = vwa.Agent(IP)
    a.keepawake(2)
    a.unlock()             # wakes the display; peels the lock screen if it is up
    a.mkdir("/ux0:/data/vwtest")
    a.put(os.path.join(HERE, "..", "out", "vwbench.vpk"), "/ux0:/data/vwtest/vwbench.vpk")
    a.put(vpk, "/ux0:/data/vwtest/vwshell.vpk")
    a.log(f"vw_install_test {label}: installing test build")
    shell_ftp(a, "VITASHELL")
    s, r = prom("ux0:data/vwtest/vwshell.vpk")
    print(ts(), f"VWSHELL01 installed ({s:.1f}s, {r.strip()})")
    try:
        a.rm("/ux0:/data/VitaShell/perf.log")
    except Exception:
        pass
    shell_ftp(a, "VWSHELL01")
    a.log(f"vw_install_test {label}: installs")
    checked = False
    for prof in ("many_small", "mixed"):
        for _ in range(repeat):
            run([PY, "device_test.py", "--ip", IP, "run", "--label", label, "--profiles", prof])
            if verify and not checked and prof == "many_small":
                code, _ = run([PY, "verify_install.py", "--ip", IP, os.path.join(VPK, f"{prof}.vpk"), "/ux0:/app/VWBENCH01"])
                if code != 0:
                    raise SystemExit(f"VERIFY FAILED after {prof} with label {label}")
                checked = True
    out = os.path.join(HERE, "results", f"{label}_perf.log")
    try:
        a.get("/ux0:/data/VitaShell/perf.log", out)
        print(open(out).read())
    except Exception as e:
        print(ts(), "no perf.log:", e)
    s, r = prom("ux0:data/vwtest/vwbench.vpk")
    print(ts(), f"VWBENCH01 restored ({s:.1f}s, {r.strip()})")
    a.close()
    shell_ftp(a, "VITASHELL")
    a.keepawake(1)
    print(ts(), "done")
    run([PY, "device_test.py", "report"])


if __name__ == "__main__":
    main(sys.argv[1:])
