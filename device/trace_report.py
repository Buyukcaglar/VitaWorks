"""Analyse a vwtrace kernel trace (trace.bin) against vwbench's op log (trace_ops.csv).

  python trace_report.py results/trace.bin results/trace_ops.csv

For every file operation the app timed (open/write/close/mkdir/remove/...), lists the SD sector
commands that ran inside it, then summarises per phase: commands per op, sectors per command,
time inside card commands vs total op time.
"""
import csv, struct, sys
from collections import defaultdict

HDR = struct.Struct("<8I")
REC = struct.Struct("<IIIIiII")  # t_start dur sector nsect ret op ctx

def load_trace(path):
    d = open(path, "rb").read()
    magic, ver, count, dropped, unmatched, t0, ctx, rsize = HDR.unpack_from(d, 0)
    assert magic == 0x52545756 and rsize == REC.size, (hex(magic), rsize)
    recs = [REC.unpack_from(d, HDR.size + i * REC.size) for i in range(count)]
    return dict(count=count, dropped=dropped, unmatched=unmatched, t0=t0, ctx=ctx), [
        dict(t=r[0], dur=r[1], sector=r[2], nsect=r[3], ret=r[4], write=bool(r[5] & 1), sd2v=bool(r[5] & 2), ctx=r[6], op=r[5])
        for r in recs]

def load_ops(path):
    return [dict(t0=int(r["t0_us"]), t1=int(r["t1_us"]), op=r["op"], phase=r["phase"], idx=int(r["idx"]),
                 ret=r["ret"], bytes=int(r["bytes"])) for r in csv.DictReader(open(path))]

def main(trace_path, ops_path):
    h, recs = load_trace(trace_path)
    ops = load_ops(ops_path)
    print(f"trace: {h['count']} commands, dropped {h['dropped']}, not SD2Vita context {h['unmatched']}")
    if h["unmatched"]:
        print("  contexts seen:", sorted({hex(r['ctx']) for r in recs}), "SD2Vita ctx", hex(h["ctx"]))
    recs.sort(key=lambda r: r["t"])
    sd = [r for r in recs if r["sd2v"]] or recs

    # idle phases: background traffic rate
    for o in ops:
        if o["op"] == "mark":
            inside = [r for r in sd if o["t0"] <= r["t"] < o["t1"]]
            print(f"{o['phase']:>8}: {len(inside)} commands in {(o['t1'] - o['t0']) / 1e6:.1f} s of idle")

    per_phase = defaultdict(lambda: defaultdict(list))
    examples = {}
    for o in ops:
        if o["op"] == "mark":
            continue
        inside = [r for r in sd if o["t0"] <= r["t"] < o["t1"]]
        key = (o["phase"], o["op"])
        s = per_phase[key]
        s["op_ms"].append((o["t1"] - o["t0"]) / 1e3)
        s["cmds"].append(len(inside))
        s["wcmds"].append(sum(r["write"] for r in inside))
        s["rcmds"].append(sum(not r["write"] for r in inside))
        s["card_ms"].append(sum(r["dur"] for r in inside) / 1e3)
        s["wsect"].extend(r["nsect"] for r in inside if r["write"])
        s["wdur"].extend(r["dur"] / 1e3 for r in inside if r["write"])
        if o["idx"] == 5 and inside:
            examples[key] = inside

    avg = lambda v: sum(v) / len(v) if v else 0
    print(f"\n{'phase':<13}{'op':<8}{'n':>4}{'op ms':>8}{'card ms':>9}{'writes':>8}{'reads':>7}"
          f"{'sect/write':>11}{'ms/write':>9}")
    for (phase, op), s in per_phase.items():
        print(f"{phase:<13}{op:<8}{len(s['op_ms']):>4}{avg(s['op_ms']):>8.2f}{avg(s['card_ms']):>9.2f}"
              f"{avg(s['wcmds']):>8.2f}{avg(s['rcmds']):>7.2f}{avg(s['wsect']):>11.1f}{avg(s['wdur']):>9.2f}")

    print("\nexample commands (op #5 of each kind): R/W sector+count duration")
    for (phase, op), inside in examples.items():
        print(f"  {phase} {op}: " + ", ".join(
            f"{'W' if r['write'] else 'R'} {r['sector']}+{r['nsect']} {r['dur'] / 1e3:.1f}ms" for r in inside[:12]))

    # all writes outside any app op (e.g. delayed flushes)
    spans = [(o["t0"], o["t1"]) for o in ops if o["op"] != "mark"]
    lo, hi = min(s[0] for s in spans), max(s[1] for s in spans)
    stray = [r for r in sd if lo <= r["t"] < hi and not any(a <= r["t"] < b for a, b in spans)]
    print(f"\ncommands between app ops (async flushes or other processes): {len(stray)}, "
          f"{sum(r['dur'] for r in stray) / 1e3:.1f} ms")

    # create cost as one folder fills up (script 2): per 50 files, open+close time and card commands
    grow = [o for o in ops if o["phase"] == "grow_create"]
    if grow:
        print("\nfolder growth: files already in folder -> per-file create (open+close)")
        print(f"{'files':>9}{'ms':>8}{'card ms':>9}{'reads':>7}{'writes':>8}{'sect/read':>10}")
        for b0 in range(0, max(o["idx"] for o in grow) + 1, 50):
            sel = [o for o in grow if b0 <= o["idx"] < b0 + 50]
            n = len({o["idx"] for o in sel})
            inside = [r for o in sel for r in sd if o["t0"] <= r["t"] < o["t1"]]
            rd = [r for r in inside if not r["write"]]
            print(f"{b0:>4}-{b0 + 49:<4}{sum(o['t1'] - o['t0'] for o in sel) / 1e3 / n:>8.2f}"
                  f"{sum(r['dur'] for r in inside) / 1e3 / n:>9.2f}{len(rd) / n:>7.1f}"
                  f"{(len(inside) - len(rd)) / n:>8.1f}{sum(r['nsect'] for r in rd) / max(len(rd), 1):>10.1f}")

    # exFAT mkdir observer (op 4): predicted sector vs the next SD2Vita write actually issued
    obs = [r for r in recs if r["op"] == 4] if "op" in recs[0] else []
    if obs:
        writes = [r for r in sd if r["write"]]
        diffs, sizes_ok, lrs, per_cluster = defaultdict(int), 0, defaultdict(int), defaultdict(list)
        for o in obs:
            nxt = next((w for w in writes if w["t"] >= o["t"]), None)
            lrs[hex(o["dur"])] += 1
            per_cluster[o["ctx"]].append(o["ret"])
            if nxt and o["sector"] != 0xFFFFFFFF:
                diffs[nxt["sector"] - o["sector"]] += 1
                sizes_ok += nxt["nsect"] == (o["nsect"] & 0xFFFF)
        print(f"\nexFAT write_unit observer: {len(obs)} calls, return addresses {dict(lrs)}")
        print(f"  sectors per unit / per cluster: {(obs[0]['nsect'] & 0xFFFF)} / {obs[0]['nsect'] >> 16}")
        print(f"  actual - predicted sector: {dict(diffs)}  (one value = formula right up to the partition offset)")
        print(f"  next write had the predicted size: {sizes_ok}/{len(obs)}")
        for c, idxs in list(per_cluster.items())[:12]:
            print(f"  cluster {c}: {len(idxs)} calls, idx {min(idxs)}..{max(idxs)}")

    w = [r for r in sd if r["write"]]
    sizes = defaultdict(int)
    for r in w:
        sizes[r["nsect"]] += 1
    print("write size histogram (sectors: count):", dict(sorted(sizes.items())[:16]))

if __name__ == "__main__":
    main(*sys.argv[1:3])
