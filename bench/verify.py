"""verify.py <vpk> <extract_dir>: every zip member must exist in extract_dir with identical bytes, nothing extra."""
import hashlib, os, sys, zipfile
vpk, root = sys.argv[1], sys.argv[2]
want = {}
with zipfile.ZipFile(vpk) as z:
    for i in z.infolist():
        if not i.is_dir():
            want[i.filename] = hashlib.sha1(z.read(i)).hexdigest()
got = {}
for d, _, fs in os.walk(root):
    for f in fs:
        p = os.path.join(d, f)
        with open(p, "rb") as fh:
            got[os.path.relpath(p, root).replace(os.sep, "/")] = hashlib.sha1(fh.read()).hexdigest()
missing = sorted(set(want) - set(got)); extra = sorted(set(got) - set(want))
bad = sorted(k for k in set(want) & set(got) if want[k] != got[k])
ok = not (missing or extra or bad)
print(f"verify {os.path.basename(vpk)}: {'OK' if ok else 'FAIL'} files={len(want)} missing={len(missing)} extra={len(extra)} mismatched={len(bad)}")
sys.exit(0 if ok else 1)
