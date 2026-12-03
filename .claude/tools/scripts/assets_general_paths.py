"""Fonts, music and config move to staged/client/data/general, the client's paths with them (HH-0609).

--dry-run lists, --verify checks the result, no option applies. Fonts and music the archive already holds are removed."""
import glob
import hashlib
import os
import re
import subprocess
import sys
ROOT = r"C:\Users\ShadowEvil\source\Helbreath-Heldenian-Project"
os.chdir(ROOT)
D = "staged/client/data/general/"
ARC = "working/archive/data_trial/archive/"
GONE = ["fonts/liberation_serif_italic.ttf", "fonts/liberation_serif_bold_italic.ttf", "music/carol0.wav", "music/carol1.wav", "music/carol2.wav"]
CODE = {
	"sources/client/audio_manager.cpp": [('"music/"', '"data/general/music/"', 1)],
	"sources/client/agent_bridge.cpp": [('"contents/animations.json"', '"data/general/config/animations.json"', 1)],
	"sources/client/dialog_box_debug_menu.cpp": [('"contents/animations.json"', '"data/general/config/animations.json"', 1)],
	"sources/client/map_data.cpp": [('"contents/animations.json"', '"data/general/config/animations.json"', 1)],
	"sources/client/game_fonts.h": [('"fonts/', '"data/general/fonts/', 6)],
	"sources/client/panel_kit.cpp": [('"fonts/"', '"data/general/fonts/"', 1)],
	"sources/client/screen_loading.cpp": [('"fonts/', '"data/general/fonts/', 1)],
	"sources/client/screen_login.cpp": [('"fonts/', '"data/general/fonts/', 1)],
	"sources/client/screen_quit.cpp": [('"fonts/', '"data/general/fonts/', 1)],
	"sources/dependencies/shared/render/text_renderer.h": [('"fonts/', '"data/general/fonts/', 4)],
}
sha = lambda p: hashlib.sha256(open(p, "rb").read()).hexdigest()
tracked = subprocess.run(["git", "ls-files", "staged/client/fonts", "staged/client/music", "staged/client/contents/animations.json"], capture_output=True, text=True, check=True).stdout.split()
moves = {p: D + ("config/animations.json" if p.endswith(".json") else p[len("staged/client/"):]) for p in tracked if p[len("staged/client/"):] not in GONE}
mode = sys.argv[1] if len(sys.argv) > 1 else "apply"
if mode == "--verify":
	assert not tracked, tracked
	for p, subs in CODE.items():
		s = open(p, encoding="utf-8", newline="").read()
		for a, b, n in subs:
			assert s.count(b) == n and a not in s.replace(b, ""), (p, a)
	got = glob.glob(D + "**/*.*", recursive=True)
	for f in got:
		r = f.replace("\\", "/")[len(D):]
		assert sha(f) == sha("staged/client/data_trial/general/" + r), r
	named = set()
	for p in glob.glob("sources/**/*.cpp", recursive=True) + glob.glob("sources/**/*.h", recursive=True):
		named |= set(re.findall(r'"(data/general/[^"]+\.(?:ttf|otf|json))"', open(p, encoding="utf-8", errors="replace").read()))
	missing = [n for n in named if not os.path.isfile("staged/client/" + n)]
	assert not missing, missing
	print("verify ok:", len(got), "files,", len(named), "paths named in code, all present")
	sys.exit(0)
for p, subs in CODE.items():
	s = open(p, encoding="utf-8", newline="").read()
	for a, b, n in subs:
		assert s.count(a) == n, (p, a, s.count(a))
for g in GONE:
	assert sha("staged/client/" + g) == sha(ARC + g), g
for a, b in moves.items():
	assert sha(a) == sha("staged/client/data_trial/" + b[len("staged/client/data/"):]), a
	print("move", a, "->", b)
print("remove", GONE, "(same bytes in", ARC + ")")
print("code", {p: sum(n for _, _, n in s) for p, s in CODE.items()})
if mode == "--dry-run":
	sys.exit(0)
assert mode == "apply"
for a, b in moves.items():
	os.makedirs(os.path.dirname(b), exist_ok=True)
	subprocess.run(["git", "mv", a, b], check=True)
for g in GONE:
	subprocess.run(["git", "rm", "-q", "staged/client/" + g], check=True)
for p, subs in CODE.items():
	s = open(p, encoding="utf-8", newline="").read()
	for a, b, n in subs:
		s = s.replace(a, b)
	open(p, "w", encoding="utf-8", newline="").write(s)
