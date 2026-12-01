"""Run one VW Bench mode on the Vita through vwagent and fetch its results; no one at the console.

  python run_vwbench_mode.py <flag> [--reboot-after] [--fetch name ...] [--timeout s] [--tag name]

Sets ux0:data/vwbench/<flag>, launches VWBENCH01, waits for it to exit, removes the flag, copies
results.txt (new part only) and the listed files into results/, optionally reboots (to unload
runtime kernel modules) and unlocks the lock screen afterwards.
"""
import os, sys, time
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "vwagent", "host"))
import vwa

D = "/ux0:/data/vwbench"
HERE = os.path.dirname(os.path.abspath(__file__))


def ts():
    return time.strftime("%H:%M:%S")


def main(argv):
    flag = argv[0]
    fetch = []
    if "--fetch" in argv:
        i = argv.index("--fetch") + 1
        while i < len(argv) and not argv[i].startswith("--"):
            fetch.append(argv[i]); i += 1
    timeout = int(argv[argv.index("--timeout") + 1]) if "--timeout" in argv else 600
    tag = argv[argv.index("--tag") + 1] if "--tag" in argv else flag
    a = vwa.Agent()
    attach = "--attach" in argv   # a run started earlier is still going: just wait for it
    old_len = int(argv[argv.index("--old-len") + 1]) if "--old-len" in argv else None
    if not attach:
        s = a.state()
        if s["apps"]:
            print(ts(), "closing", [x["titleid"] for x in s["apps"]]); a.close()
        old_len = len(a.get(f"{D}/results.txt")) if a.exists(f"{D}/results.txt") else 0
        for f in fetch:
            if a.exists(f"{D}/{f}"):
                a.rm(f"{D}/{f}")
        a.put(b"1", f"{D}/{flag}")
        a.log(f"run_vwbench_mode {flag} start")
        print(ts(), "launch VWBENCH01 with", flag)
        a.launch("VWBENCH01")
        # VW Bench draws nothing, so it never owns the screen: watch the running list instead
        t1 = time.time()
        # (quick modes may finish before the first poll: a grown results.txt also counts)
        while "VWBENCH01" not in a.running() and len(a.get(f"{D}/results.txt")) <= old_len:
            if time.time() - t1 > 30:
                raise TimeoutError("VWBENCH01 did not start")
            time.sleep(0.5)
    print(ts(), "VWBENCH01 running, waiting for it to finish")
    t0 = time.time()
    a.wait_app_exit("VWBENCH01", timeout, poll=2)
    print(ts(), f"app exited after {time.time() - t0:.0f} s")
    a.rm(f"{D}/{flag}")
    new = a.get(f"{D}/results.txt")[old_len or 0:].decode(errors="replace")
    out = os.path.join(HERE, "results")
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, f"{tag}_results.txt"), "w") as o:
        o.write(new)
    print(new[-1500:])
    for f in fetch:
        if a.exists(f"{D}/{f}"):
            a.get(f"{D}/{f}", os.path.join(out, f"{tag}_{f}"))
            print(ts(), "fetched", f)
        else:
            print(ts(), "MISSING", f)
    if "--reboot-after" in argv:
        print(ts(), "rebooting")
        a.reboot(wait=True)
        a.unlock()
        print(ts(), "back, unlocked")


if __name__ == "__main__":
    main(sys.argv[1:])
