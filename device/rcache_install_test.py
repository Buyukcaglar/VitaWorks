"""vwrcache A/B: VPK install times without and with the read cache, plus byte-for-byte checks.

Driven entirely through vwagent (nobody at the console):
  1. VitaShell + its FTP (PROM installs), baseline installs (cache off)
  2. restore VWBENCH01 (the test VPKs install over it), load vwrcache via VW Bench (rcache_only)
  3. same installs with the cache on; after each one compare the installed app with its VPK
  4. restore VWBENCH01, reboot (unloads the cache), unlock

  python rcache_install_test.py [--skip-baseline] [--repeat 2]
"""
import io, os, socket, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "vwagent", "host"))
import vwa

IP = vwa.DEFAULT_HOST   # $VWA_HOST or vwagent/host/.vwa_host
VPK = os.path.join(HERE, "..", "out", "device_vpk")
PY = sys.executable


def ts():
    return time.strftime("%H:%M:%S")


def port_open(p):
    s = socket.socket(); s.settimeout(3)
    try:
        s.connect((IP, p)); return True
    except OSError:
        return False
    finally:
        s.close()


def vitashell_ftp(a):
    if "VITASHELL" in a.running() and port_open(1337):
        return
    a.close()
    a.launch("VITASHELL")
    a.wait_foreground("VITASHELL", 30)
    time.sleep(2)
    a.press("select")      # start FTP; a dialog offers to keep it in the background
    time.sleep(1.5)
    a.press("cross")       # OK
    for _ in range(20):
        if port_open(1337):
            print(ts(), "VitaShell FTP up"); return
        time.sleep(0.5)
    a.screenshot_png(os.path.join(HERE, "results", "vitashell_ftp_fail.png"))
    raise RuntimeError("VitaShell FTP did not start (screenshot saved)")


def prom(path, timeout=900):
    import ftplib
    f = ftplib.FTP(timeout=timeout); f.connect(IP, 1337); f.login()
    t = time.time(); r = f.sendcmd(f"PROM {path}"); s = time.time() - t
    f.quit()
    return s, r


def run(cmd):
    print(ts(), "$", " ".join(cmd))
    p = subprocess.run(cmd, cwd=HERE, capture_output=True, text=True)
    out = (p.stdout + p.stderr).strip()
    print(out[-1500:])
    return p.returncode, out


def installs(a, label, repeat, verify):
    vitashell_ftp(a)
    for prof in ("many_small", "mixed"):
        for r in range(repeat):
            run([PY, "device_test.py", "--ip", IP, "run", "--label", label, "--profiles", prof])
            if verify:
                code, out = run([PY, "verify_install.py", "--ip", IP, os.path.join(VPK, f"{prof}.vpk"), "/ux0:/app/VWBENCH01"])
                if code != 0:
                    raise SystemExit(f"VERIFY FAILED after {prof} run {r + 1} with label {label}")


def restore_vwbench(a):
    vitashell_ftp(a)
    s, r = prom("ux0:data/vwtest/vwbench.vpk")
    print(ts(), f"VWBENCH01 restored ({s:.1f}s, {r.strip()})")


def main(argv):
    repeat = int(argv[argv.index("--repeat") + 1]) if "--repeat" in argv else 2
    a = vwa.Agent(IP)
    a.keepawake(2)            # display stays on: the shell does not launch apps while it is off
    a.raw("screen on")
    import zipfile             # the installed app must carry the current vwrcache build
    z = zipfile.ZipFile(os.path.join(HERE, "..", "out", "vwbench.vpk"))
    for n in ("vwrcache.skprx", "eboot.bin"):
        a.put(z.read(n), f"/ux0:/app/VWBENCH01/{n}")
    a.mkdir("/ux0:/data/vwtest")
    a.put(os.path.join(HERE, "..", "out", "vwbench.vpk"), "/ux0:/data/vwtest/vwbench.vpk")
    st = a.raw("state")
    if "--skip-baseline" not in argv:
        a.log("rcache A/B: baseline installs")
        installs(a, "rcache-off", repeat, verify=True)
        restore_vwbench(a)
    a.close()
    if "--cache-loaded" not in argv:   # loaded earlier this boot: loading twice would stack the hooks
        a.log("rcache A/B: loading vwrcache")
        run([PY, "run_vwbench_mode.py", "rcache_only", "--fetch", "vwrcache_status.bin", "--tag", "rcache_ab", "--timeout", "60"])
    import struct
    stt = struct.unpack("<5I", open(os.path.join(HERE, "results", "rcache_ab_vwrcache_status.bin"), "rb").read()[:20])
    print(ts(), "vwrcache status step", stt[1])
    if stt[1] != 6:
        raise SystemExit("vwrcache did not install its read hook; stopping")
    a.log("rcache A/B: cache-on installs")
    installs(a, "rcache-on", repeat, verify=True)
    restore_vwbench(a)
    a.close()
    print(ts(), "rebooting to unload vwrcache")
    a.reboot(wait=True)
    a.unlock()
    a.keepawake(1)
    print(ts(), "done")
    run([PY, "device_test.py", "report"])


if __name__ == "__main__":
    main(sys.argv[1:])
