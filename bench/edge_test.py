"""Differential edge-case tests: baseline vs fixed archive.c must behave identically.

Run from run_edge.sh (needs built harnesses + many_small.vpk). For each case both variants
extract the same archive; we compare return code, progress total, and the resulting tree.
Cancel cases only require: both report cancel (result=0) and no truncated file is left behind.
"""
import hashlib, io, os, re, shutil, subprocess, sys, zipfile

BENCH = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.expanduser("~/vw/bench")
SFO = open(os.path.join(WORK, "vpk", "_sfo.bin"), "rb").read() if os.path.exists(os.path.join(WORK, "vpk", "_sfo.bin")) else None

def make_edge_names(path):
    import mkvpk_shim as m
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("sce_sys/param.sfo", m.param_sfo("VWTEST001"))
        z.writestr("Data/A.bin", b"A" * 70000)
        z.writestr("data/b.bin", b"b" * 1000)                      # same folder, different case
        z.writestr("dup.bin", b"first" * 100)
        z.writestr("dup.bin", b"second" * 100)                     # duplicate: first must win
        z.writestr(zipfile.ZipInfo("emptydir/"), b"")               # explicit empty dir entry
        z.writestr(zipfile.ZipInfo("dir2/"), b"")
        z.writestr("dir2/x.bin", os.urandom(300000))
        z.writestr("./dot/x.bin", b"dot" * 50)
        z.writestr("a/b/c/d/e/f/g.bin", b"deep" * 5000)
        z.writestr("zero.bin", b"")
        z.writestr(zipfile.ZipInfo("stored.bin"), os.urandom(200000))  # ZIP_STORED
        z.writestr("sp ace/name.bin", b"space in name")

def make_utf8(path):
    import mkvpk_shim as m
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("sce_sys/param.sfo", m.param_sfo("VWTEST001"))
        z.writestr("ümläut/ü.bin", b"utf8 name")  # sets the zip UTF-8 flag

def make_corrupt(src, path):
    data = bytearray(open(src, "rb").read())
    with zipfile.ZipFile(src) as z:
        info = [i for i in z.infolist() if i.filename.startswith("data/") and i.compress_size > 4096][100]
    # local header is 30 bytes + name + extra; flip bytes in the middle of the compressed data
    off = info.header_offset + 30 + len(info.filename.encode()) + len(info.extra) + info.compress_size // 2
    for k in range(16):
        data[off + k] ^= 0xFF
    open(path, "wb").write(data)
    return info.filename

def tree(root):
    out = {}
    for d, dirs, fs in os.walk(root):
        for x in dirs:
            out[os.path.relpath(os.path.join(d, x), root) + "/"] = "dir"
        for f in fs:
            p = os.path.join(d, f)
            out[os.path.relpath(p, root)] = hashlib.sha1(open(p, "rb").read()).hexdigest()
    return out

def run(variant, vpk, sub="", cancel=None, extra_env=None):
    root = os.path.join(WORK, f"edge_{variant}")
    shutil.rmtree(root, ignore_errors=True); os.makedirs(os.path.join(root, "ux0"))
    shutil.copy(vpk, os.path.join(root, "ux0", "t.vpk"))
    env = dict(os.environ, VW_ROOT=root, VW_SUB=sub)
    if isinstance(cancel, int): env["VW_CANCEL_AT"] = str(cancel)
    env.update(extra_env or {})
    p = subprocess.run([os.path.join(BENCH, "build", variant, "harness"), "ux0:t.vpk", variant],
                       env=env, capture_output=True, text=True)
    m = re.search(r"extract result=(-?\d+) progress=(\d+)/(\d+)", p.stderr)
    res = (int(m.group(1)), int(m.group(3))) if m else (None, None)
    return res, tree(os.path.join(root, "ux0", "data", "pkg")), p.stderr.strip().splitlines()[-1:]

def complete_files_only(t, vpk):
    with zipfile.ZipFile(vpk) as z:
        want = {i.filename: hashlib.sha1(z.read(i)).hexdigest() for i in z.infolist() if not i.is_dir()}
    return all(v == "dir" or want.get(k) == v for k, v in t.items())

def main():
    sys.path.insert(0, BENCH)
    import importlib.util
    spec = importlib.util.spec_from_file_location("mkvpk_shim", os.path.join(BENCH, "mkvpk.py"))
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m); sys.modules["mkvpk_shim"] = m
    vdir = os.path.join(WORK, "vpk")
    edge = os.path.join(vdir, "edge_names.vpk"); make_edge_names(edge)
    utf8 = os.path.join(vdir, "edge_utf8.vpk"); make_utf8(utf8)
    small = os.path.join(vdir, "many_small.vpk")
    corrupt = os.path.join(vdir, "edge_corrupt.vpk"); bad = make_corrupt(small, corrupt)
    cases = [
        ("edge names: full extract", edge, "", None),
        ("edge names: subfolder (case-insensitive 'data/')", edge, "data/", None),
        ("edge names: nested subfolder 'a/b/'", edge, "a/b/", None),
        ("edge names: single file", edge, "a/b/c/d/e/f/g.bin", None),
        ("utf-8 flagged name (same behaviour either way)", utf8, "", "same"),
        ("many_small: subfolder 'data/d07/'", small, "data/d07/", None),
        ("many_small: single file", small, "data/d03/s3/f00123.bin", None),
        (f"corrupt entry ({bad})", corrupt, "", ("error", bad)),
        ("many_small: cancel after 5 MiB", small, "", 5 << 20),
        ("many_small: cancel after 100 KiB", small, "", 100 << 10),
    ]
    # (name, vpk, sub, mode, env) cases that need extra environment
    env_cases = [
        ("write error on 50th sceIoWrite", small, "", "werr", {"VW_FAIL_WRITE_AT": "50"}),
        ("write error on 1500th sceIoWrite", small, "", "werr", {"VW_FAIL_WRITE_AT": "1500"}),
        ("card latency model: cancel after 3 MiB", small, "", 3 << 20, {"VW_IO_MODEL": "0.05"}),
        ("card latency model: full mixed-size extract", edge, "", None, {"VW_IO_MODEL": "0.2"}),
    ]
    fails = 0
    for name, vpk, sub, cancel, extra in [c + (None,) for c in cases] + env_cases:
        (rb, mb), tb, eb = run("baseline", vpk, sub, cancel if cancel != "werr" else None, extra)
        (rf, mf), tf, ef = run("fixed", vpk, sub, cancel if cancel != "werr" else None, extra)
        if cancel == "werr":
            ok = rb is not None and rb < 0 and rb == rf and complete_files_only(tb, vpk) and complete_files_only(tf, vpk)
            detail = f"result {rb:#x}/{rf:#x}, files left {len(tb)}/{len(tf)}, no truncated file={ok}" if rb is not None and rf is not None else f"result {rb}/{rf}"
        elif isinstance(cancel, tuple):
            badf = cancel[1]
            ok = rb is not None and rb < 0 and rb == rf and badf not in tb and badf not in tf
            detail = f"result {rb}/{rf}, corrupt file left behind: {badf in tb}/{badf in tf} (order differs, so files done before the error differ: {len(tb)}/{len(tf)})"
        elif cancel == "same":
            ok = (rb, mb, tb) == (rf, mf, tf)
            detail = f"result {rb}/{rf} (None = archiveOpen rejected it), trees {'equal' if tb == tf else 'DIFFER'}"
        elif cancel:
            ok = rb == 0 and rf == 0 and complete_files_only(tb, vpk) and complete_files_only(tf, vpk)
            detail = f"result {rb}/{rf}, files left {len(tb)}/{len(tf)}, all complete={ok}"
        else:
            ok = rb is not None and rb == rf and mb == mf and tb == tf
            detail = f"result {rb}/{rf}, progress max {mb}/{mf}, entries {len(tb)}/{len(tf)}, trees {'equal' if tb == tf else 'DIFFER'}"
            if tb != tf:
                diff = sorted(set(tb.items()) ^ set(tf.items()))[:6]
                detail += f" {diff}"
        fails += not ok
        print(f"{'PASS' if ok else 'FAIL'}  {name:<52} {detail}")
    total = len(cases) + len(env_cases)
    print(f"\n{total - fails}/{total} edge cases passed")
    sys.exit(1 if fails else 0)

if __name__ == "__main__":
    main()
