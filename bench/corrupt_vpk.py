"""corrupt_vpk.py <src.vpk> <out_dir> — write damaged copies of a VPK for the single-pass test:
  bad_data_eboot  : garbage at the start of eboot.bin's compressed data (the unsafe check reads it)
  bad_data_last   : garbage at the start of the last entry's compressed data
  bad_local_hdr   : the last entry's local header signature broken (listing itself fails)
  stored_eboot    : eboot.bin stored uncompressed (different libarchive read path)
"""
import os, struct, sys, zipfile

src, out = sys.argv[1:]
data = open(src, "rb").read()
z = zipfile.ZipFile(src)
infos = z.infolist()

def data_off(zi):
    o = zi.header_offset
    nlen, xlen = struct.unpack_from("<HH", data, o + 26)
    return o + 30 + nlen + xlen

def write(name, buf):
    open(os.path.join(out, name + ".vpk"), "wb").write(buf)

eboot = next(i for i in infos if i.filename == "eboot.bin")
b = bytearray(data); o = data_off(eboot); b[o:o + 64] = os.urandom(64); write("bad_data_eboot", b)
last = max(infos, key=lambda i: i.header_offset)
b = bytearray(data); o = data_off(last); b[o:o + 64] = os.urandom(64); write("bad_data_last", b)
b = bytearray(data); b[last.header_offset] ^= 0xFF; write("bad_local_hdr", b)

def rebuild(name, store=()):
    p = os.path.join(out, name + ".vpk")
    with zipfile.ZipFile(p, "w") as w:
        for i in infos:
            w.writestr(i, z.read(i), compress_type=zipfile.ZIP_STORED if i.filename in store else zipfile.ZIP_DEFLATED)

rebuild("stored_eboot", store=("eboot.bin",))
