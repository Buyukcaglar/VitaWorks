"""NID -> name from vita-headers db (all firmware folders)."""
import glob, re
def load():
    m = {}
    for f in glob.glob(__file__.rsplit("\\", 1)[0].rsplit("/", 1)[0] + "/db/*/*.yml"):
        for line in open(f, encoding="utf-8", errors="replace"):
            r = re.match(r"\s+(\w+):\s*(0x[0-9A-Fa-f]+)\s*$", line)
            if r:
                m.setdefault(int(r.group(2), 16), r.group(1))
    return m
