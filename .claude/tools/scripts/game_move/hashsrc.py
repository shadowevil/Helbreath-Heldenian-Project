import sys, os, hashlib, json
roots = [r"C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project/sources/server",
         r"C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project/sources/dependencies/shared"]
out = {}
for r in roots:
    for d, ds, fs in os.walk(r):
        for f in fs:
            if ".bak_" in f or f.endswith((".obj", ".pdb", ".user")):
                continue
            p = os.path.join(d, f)
            try:
                out[p.replace("\\", "/")] = hashlib.sha256(open(p, "rb").read()).hexdigest()
            except OSError:
                pass
path = sys.argv[1]
if len(sys.argv) > 2 and sys.argv[2] == "cmp":
    old = json.load(open(path))
    diff = [k for k in set(old) | set(out) if old.get(k) != out.get(k)]
    print("changed between: %d" % len(diff))
    for k in sorted(diff):
        print("  ", k)
else:
    json.dump(out, open(path, "w"))
    print("hashed %d files" % len(out))
