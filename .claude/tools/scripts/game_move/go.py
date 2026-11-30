"""go.py WAVE: dry run -> bak guard of the files it will modify (id recorded) -> apply."""
import sys, subprocess, re, json, os
REPO = "C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project"
T = REPO + "/.claude/tools/scripts/game_move"
wave = sys.argv[1]
env = dict(os.environ, PYTHONUTF8="1")
r = subprocess.run(["python", "-X", "utf8", T + "/apply2.py", wave], capture_output=True, text=True, env=env, cwd=REPO)
print(r.stdout[-1800:])
if r.returncode != 0 or "UNRESOLVED" in r.stdout or "SKIPPED off-limits" in r.stdout:
    print(r.stderr[-1500:])
    sys.exit("dry run not clean")
mods = re.findall(r"^\s+MOD\s+sources/server/(\S+)", r.stdout, re.M)
args = ["python", REPO + "/.claude/tools/bak.py", "guard", "--force"] + ["sources/server/" + m for m in mods]
g = subprocess.run(args, capture_output=True, text=True, cwd=REPO)
print(g.stdout[-400:], g.stderr[-300:])
m = re.search(r"Checkpoint \[([0-9a-f]{8})\]", g.stdout)
if g.returncode != 0 or not m:
    sys.exit("guard failed")
bid = m.group(1)
bj = T + "/bak.json"
d = json.load(open(bj))
d[wave] = {"id": bid, "files": mods}
json.dump(d, open(bj, "w"))
a = subprocess.run(["python", "-X", "utf8", T + "/apply2.py", wave, "--apply"], capture_output=True, text=True, env=env, cwd=REPO)
print(a.stdout[-300:], a.stderr[-500:])
print("BAK", bid)
