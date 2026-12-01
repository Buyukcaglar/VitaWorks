"""Parse a dumped Vita module text segment: module info, imports (lib, NID -> stub address)."""
import re, struct

def find_modinfo(d, name):
    off = d.find(name.encode() + b"\0") - 4
    attr, ver, = struct.unpack_from("<HH", d, off)
    gp, exp_top, exp_end, imp_top, imp_end, nid = struct.unpack_from("<6I", d, off + 0x20)
    return dict(off=off, exp_top=exp_top, exp_end=exp_end, imp_top=imp_top, imp_end=imp_end, nid=nid)

def imports(d, mi):
    out, off = [], mi["imp_top"]
    while off < mi["imp_end"]:
        size, ver, attr, nfunc = struct.unpack_from("<4H", d, off)
        if size == 0x34:
            lib_nid, lib_name, _, fnid_t, fent_t = struct.unpack_from("<5I", d, off + 0x10)
        elif size == 0x24:
            lib_nid, lib_name, fnid_t, fent_t = struct.unpack_from("<4I", d, off + 0x0C)
        else:
            raise ValueError(f"import entry size {size:#x} at {off:#x}")
        out.append(dict(size=size, nfunc=nfunc, lib_nid=lib_nid, lib_name_ptr=lib_name, fnid_t=fnid_t, fent_t=fent_t))
        off += size
    return out

def resolve(d, mod_name):
    mi = find_modinfo(d, mod_name)
    imps = imports(d, mi)
    # pointers are absolute: find the load base from the library name strings
    for base_guess in {i["lib_name_ptr"] - d.find(b"Sce", i["lib_name_ptr"] & 0xFFF) for i in imps}:
        pass
    names = {m.start(): m.group().decode() for m in re.finditer(rb"Sce[A-Za-z0-9_]+(?=\0)", d)}
    base = None
    for i in imps:
        for off, n in names.items():
            b = i["lib_name_ptr"] - off
            if all((x["lib_name_ptr"] - b) in names for x in imps):
                base = b; break
        if base is not None: break
    funcs = {}
    for i in imps:
        lib = names[i["lib_name_ptr"] - base]
        for k in range(i["nfunc"]):
            nid = struct.unpack_from("<I", d, i["fnid_t"] - base + 4 * k)[0]
            ent = struct.unpack_from("<I", d, i["fent_t"] - base + 4 * k)[0]
            funcs[ent - base] = (lib, nid)
    return mi, base, funcs
