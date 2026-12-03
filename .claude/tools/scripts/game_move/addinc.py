"""addinc.py WAVE REL INCLUDE... [--apply]: insert includes (as written) after the last #include of a server source file
and record them in inserted_<WAVE>.json for proof3.py. Dry run by default (prints what it would do); --apply writes.

Same guards as apply2.py: REL is a path under sources/server (no absolute path, no '..'), the file must exist and be a
.cpp/.h, and the user's off-limits files are refused."""
import sys, json, re, os

BASE = "C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project/"
SRV = BASE + "sources/server/"
OFF_LIMITS = {"cmd_traffic.cpp", "db/database_set.cpp", "db/war_state.cpp", "db/world_content.cpp"}

args = [a for a in sys.argv[1:] if a != "--apply"]
apply_ = "--apply" in sys.argv
if len(args) < 3:
    sys.exit(__doc__)
wave, rel = args[0], args[1]
incs = args[2:]
if not re.fullmatch(r"[A-Za-z0-9_]+", wave):
    sys.exit("refused: WAVE must match [A-Za-z0-9_]+: " + wave)

if os.path.isabs(rel) or ".." in rel.replace("\\", "/").split("/") or not rel.lower().endswith((".cpp", ".h")):
    sys.exit("refused: path must be relative to sources/server, no '..', .cpp or .h: " + rel)
rel = rel.replace("\\", "/")
p = SRV + rel
real_p = os.path.normcase(os.path.realpath(p))
if real_p in {os.path.normcase(os.path.realpath(SRV + o)) for o in OFF_LIMITS}:
    sys.exit("refused: off-limits file " + rel)
if os.path.commonpath([os.path.realpath(p), os.path.realpath(SRV)]) != os.path.realpath(SRV):
    sys.exit("refused: path leaves sources/server: " + rel)
if not os.path.isfile(p):
    sys.exit("refused: no such file " + rel)

b = open(p, "rb").read()
eol = "\r\n" if b.count(b"\r\n") * 2 > b.count(b"\n") else "\n"
ls = b.decode("utf-8").split(eol)
jp = BASE + ".claude/tools/scripts/game_move/inserted_%s.json" % wave
if not os.path.isabs(jp) or not os.path.exists(os.path.dirname(jp)):
    sys.exit("refused: state folder missing: " + jp)
d = json.load(open(jp)) if os.path.exists(jp) else {}
added = []
for inc in incs:
    line = ("#include %s" % inc) if inc.startswith("<") else '#include "%s"' % inc
    if line in ls:
        continue
    last = -1
    for i, l in enumerate(ls[:200]):
        if l.lstrip("\ufeff").startswith("#include"):
            last = i
        elif re.match(r"^(class |struct |namespace |void |int |bool |static |extern |using namespace)", l) and last >= 0:
            break
    ls.insert(last + 1, line)
    added.append(line)
print(("APPLY " if apply_ else "DRY RUN ") + rel + ": would add " + str(added))
if apply_ and added:
    open(p, "wb").write(eol.join(ls).encode("utf-8"))
    d.setdefault(rel, []).extend(added)
    json.dump(d, open(jp, "w"))
    print("written, recorded in", jp)
