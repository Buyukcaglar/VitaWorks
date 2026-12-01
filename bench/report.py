"""report.py <results.jsonl>: side-by-side table of baseline vs fixed per profile/phase."""
import json, sys
rows = [json.loads(l) for l in open(sys.argv[1]) if l.strip()]
by = {}
for r in rows:
    v, p = r["label"].split("/"); by.setdefault(p, {}).setdefault(r["phase"], {})[v] = r
mib = lambda b: f"{b / 2**20:,.1f}"
print(f"\n{'profile':<11}{'phase':<17}{'variant':<9}{'cpu ms':>10}{'opens':>8}{'reads':>9}{'MiB read':>10}{'seeks':>9}{'MiB written':>12}")
for p, phases in by.items():
    for ph, vs in phases.items():
        for v in ("baseline", "fixed"):
            r = vs.get(v)
            if r:
                print(f"{p:<11}{ph:<17}{v:<9}{r['cpu_ms']:>10,.0f}{r['opens']:>8,}{r['reads']:>9,}{mib(r['read_bytes']):>10}{r['seeks']:>9,}{mib(r['write_bytes']):>12}")
    b, f = phases["extract"]["baseline"], phases["extract"]["fixed"]
    print(f"{'':<11}=> extract: read amplification {b['read_bytes'] / max(b['write_bytes'], 1):.1f}x -> {f['read_bytes'] / max(f['write_bytes'], 1):.2f}x of output; "
          f"{b['reads'] / max(f['reads'], 1):.0f}x fewer sceIoRead calls\n")
