"""Copy hba-lib's prebuilt libraries and public headers into sources/dependencies/external/hba (HH-0616; user: "Prebuilt
library", "hbalib is external so treat it as such"). Reads hba-lib, writes only the vendored folder. Prints sha256 for
refresh.md."""
import hashlib
import os
import shutil
import subprocess

os.chdir(r"C:\Users\ShadowEvil\source\Helbreath-Heldenian-Project")
H = r"C:\Users\ShadowEvil\source\Helbreath-SDL\hba-lib"
D = "sources/dependencies/external/hba/"
COMMIT = "bc2d2512a227d860ad8573afb0c14d156fcfd778"
head = subprocess.run(["git", "-C", H, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
dirty = subprocess.run(["git", "-C", H, "status", "--porcelain", "--", "projects/hba", "external", "CMakeLists.txt"], capture_output=True, text=True).stdout
assert head == COMMIT and not dirty, (head, dirty)
copies = {}
for n in sorted(os.listdir(H + r"\projects\hba\include\hba")):
    copies["include/hba/" + n] = H + r"\projects\hba\include\hba\\" + n
for cfg in ("debug", "release"):
    for n in ("hba.lib", "hba.pdb", "zstd.lib", "zstd.pdb"):
        copies["lib/x64/%s/%s" % (cfg, n)] = H + r"\build\bin\x64\%s\%s" % (cfg, n)
for cfg, suffix in (("release", ""), ("debug", "d")):
    for n in ("hba", "zstd"):
        copies["lib/linux/x64/lib%s%s.a" % (n, suffix)] = H + r"\build\cmake-linux-%s\lib\lib%s.a" % (cfg, n)
copies["licences/hba-lib.txt"] = H + r"\LICENSE"
copies["licences/zstd.txt"] = H + r"\external\zstd\LICENSE"
for sub in ("include", "lib", "licences"):
    assert not os.path.exists(D + sub), "remove " + D + sub + " first"
for dst, src in copies.items():
    os.makedirs(os.path.dirname(D + dst), exist_ok=True)
    shutil.copy2(src, D + dst)
xx = open(H + r"\external\xxhash\xxhash.h", encoding="utf-8", errors="replace").read()
start, end = xx.index("/*"), xx.index("*/") + 2
open(D + "licences/xxhash.txt", "w", encoding="utf-8", newline="\n").write(xx[start:end] + "\n")
for dst in sorted(copies) + ["licences/xxhash.txt"]:
    if dst.startswith(("lib/", "include/")):
        b = open(D + dst, "rb").read()
        print("| `%s` | %d | `%s` |" % (dst, len(b), hashlib.sha256(b).hexdigest()))
