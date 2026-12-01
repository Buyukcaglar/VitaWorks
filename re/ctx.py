import vitamod, nids, thumbdis
N=nids.load()
d=open("../device/results/dump/SceExfatfs_seg0.bin","rb").read()
mi, base, funcs = vitamod.resolve(d, "SceExfatfs")
stubs={o:N.get(nid, hex(nid)) for o,(lib,nid) in funcs.items()}
D=thumbdis.Dis(d, base, stubs)
def callers(f): return sorted({D.func_start(c) for c in D.calls[f]})
def fend(f):
    # next function start after f
    o=f+2
    while o < len(d):
        i=D.ins.get(o)
        if i and i.mnemonic in ("push","push.w") and "lr" in i.op_str: return o
        o+=2
    return len(d)
