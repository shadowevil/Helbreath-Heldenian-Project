"""HH-0140 / d-061: set the NPC frame times of animations.json to the official 2.20 client's.

Source: Original-Helbreath/2.20-Client-Source, MapData.cpp at SOURCE_SHA, the CMapData constructor's m_stFrame
table. The constructor is replayed in file order by literal owner type index (unset cells 0 frames / 0 ms, Move 8
frames), exactly as the 2.20 client leaves the table.

Rules (d-061: "We should match that of 2.20"):
  - Owner types 10-69 are tabled in 2.20 and take its frame_ms for every action ours lists.
  - Owner types 70+ (2.20 has DEF_TOTALCHARACTERS 80 but tables nothing past 69) are added after 2.20: kept, listed.
  - Only frame_ms is written. Frame counts are tied to our sprites and to the frame-event indices, so a count that
    differs is listed for the Coordinator, never applied.
  - A 2.20 cell of 0 ms over a non-zero one of ours is kept and listed: in 2.20 a 0 ms clip advances every tick, in
    our loader it never advances.
  - Players (1-6), the default kind, events and _about are never touched. The edit is in place on each clip line.

Usage:
  python hh0140_match_220.py [--source MapData.cpp] --dry-run   diff table, writes nothing
  python hh0140_match_220.py [--source MapData.cpp] --apply     write the 2.20 frame times
  python hh0140_match_220.py --verify                           loader range checks on the file on disk
Without --source the file is fetched with gh api at SOURCE_SHA.
"""
import json
import re
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
JSON_PATH = REPO / "staged" / "client" / "contents" / "animations.json"
LOADER = REPO / "sources" / "client" / "animation" / "animation_data.cpp"
SOURCE_REPO = "Original-Helbreath/2.20-Client-Source"
SOURCE_SHA = "0bd95d074b4c482ccd502d95b89e5e9515842032"
TOTAL_CHARACTERS = 80  # 2.20 DEF_TOTALCHARACTERS
TABLED = range(10, 70)  # the owner types the 2.20 constructor sets
ACTIONS = {"STOP": "stop", "MOVE": "move", "RUN": "run", "ATTACK": "attack", "MAGIC": "magic", "GETITEM": "get_item",
	"DAMAGE": "damage", "DAMAGEMOVE": "damage_move", "ATTACKMOVE": "attack_move", "DYING": "dying"}
ASSIGN = re.compile(r"^\s*m_stFrame\[(\d+)\]\[DEF_OBJECT(\w+)\]\.m_s(MaxFrame|FrameTime)\s*=\s*(\d+(?:\s*\+\s*\d+)*)\s*;"
	r"\s*(//.*)?$")
CLIP_LINE = re.compile(r'^(\t\t\t\t"(\w+)": \{"frames": (\d+), "frame_ms": )(\d+)(.*)$')


def source_text(argv):
	if "--source" in argv:
		return Path(argv[argv.index("--source") + 1]).read_bytes().decode("utf-8")
	out = subprocess.run(["gh", "api", "-H", "Accept: application/vnd.github.raw",
		"repos/%s/contents/MapData.cpp?ref=%s" % (SOURCE_REPO, SOURCE_SHA)], capture_output=True, check=True)
	return out.stdout.decode("utf-8")


def replay_220(text):
	"""{(owner_type, action): [max_frame, frame_ms]} as the 2.20 constructor leaves it, and the quirks seen."""
	lines = text.splitlines()
	start = next(i for i, l in enumerate(lines) if l.startswith("CMapData::CMapData("))
	end = next(i for i in range(start, len(lines)) if lines[i] == "}")
	cells = {(t, a): [7 if a == "move" else 0, 0] for t in range(TOTAL_CHARACTERS) for a in ACTIONS.values()}
	label, block, quirks, count = None, None, [], 0
	for n in range(start, end):
		l = lines[n]
		comment = re.match(r"^\s*//\s*(.+?)\s*$", l)
		if comment:
			label, block = comment.group(1), None
			continue
		if not re.search(r"m_stFrame\[\d", l):
			continue  # the two loops: Move max 7 for all (above), players 1-6 (not ours to set)
		m = ASSIGN.match(l)
		if not m:
			raise SystemExit("unparsed 2.20 table line %d: %s" % (n + 1, l.strip()))
		t, a = int(m.group(1)), ACTIONS[m.group(2)]
		cells[(t, a)][0 if m.group(3) == "MaxFrame" else 1] = sum(int(p) for p in m.group(4).split("+"))
		count += 1
		if block is None:
			block = t  # the first index under a label is the block's type
		elif t != block:
			quirks.append("line %d under '%s' (type %d) writes owner type %d: %s" % (n + 1, label, block, t, l.strip()))
	return cells, quirks, count


def read_ours(text):
	"""[(line_index, owner_types, kind_name, action, frames, frame_ms)] for every clip line, and kind -> types."""
	clips, kind, types = [], None, []
	for i, l in enumerate(text.split("\n")):
		m = re.match(r'^\t\t\t"name": "(\w+)",$', l)
		if m:
			kind = m.group(1)
			continue
		m = re.match(r'^\t\t\t"owner_types": (\[.*\]),$', l)
		if m:
			types = json.loads(m.group(1))
			continue
		m = CLIP_LINE.match(l)
		if m:
			clips.append((i, types, kind, m.group(2), int(m.group(3)), int(m.group(4))))
	return clips


def verify(text):
	src = LOADER.read_text(encoding="utf-8")
	max_frames = int(re.search(r"constexpr int max_frames = (\d+);", src).group(1))
	max_frame_ms = int(re.search(r"constexpr int max_frame_ms = (\d+);", src).group(1))
	root = json.loads(text)
	bad = 0
	for k in root["kinds"]:
		for name, c in k["actions"].items():
			if not (1 <= c["frames"] <= max_frames and 0 <= c["frame_ms"] <= max_frame_ms):
				print("OUT OF RANGE: kind %s %s frames %d frame_ms %d" % (k["name"], name, c["frames"], c["frame_ms"]))
				bad += 1
			for e in c.get("events", []):
				if not 0 <= e["frame"] <= c["frames"]:
					print("EVENT OUT OF RANGE: kind %s %s frame %d of %d" % (k["name"], name, e["frame"], c["frames"]))
					bad += 1
	print("verify: %d kinds, %d problems (max_frames %d, max_frame_ms %d from the loader)" % (
		len(root["kinds"]), bad, max_frames, max_frame_ms))
	return bad


def main(argv):
	text = JSON_PATH.read_bytes().decode("utf-8")
	if "--verify" in argv:
		return 1 if verify(text) else 0
	if "--dry-run" not in argv and "--apply" not in argv:
		print(__doc__)
		return 2
	cells, quirks, count = replay_220(source_text(argv))
	clips = read_ours(text)
	lines = text.split("\n")
	changed, same, kept_zero, count_diff, listed = [], 0, [], [], set()
	later = sorted({t for _, types, *_ in clips for t in types if t >= 70})
	for i, types, kind, action, frames, ms in clips:
		if len(types) != 1 or types[0] not in TABLED:
			continue  # players, default, and the types added after 2.20
		t = types[0]
		listed.add((t, action))
		max_220, ms_220 = cells[(t, action)]
		if max_220 + 1 != frames:
			count_diff.append((t, kind, action, frames, max_220 + 1))
		if ms_220 == ms:
			same += 1
		elif ms_220 == 0:
			kept_zero.append((t, kind, action, ms))
		else:
			changed.append((t, kind, action, ms, ms_220))
			lines[i] = CLIP_LINE.sub(lambda m: m.group(1) + str(ms_220) + m.group(5), lines[i])
	unlisted = [(t, a, c) for (t, a), c in sorted(cells.items()) if t in TABLED and c[1] and (t, a) not in listed]
	tabled_types = sorted({t for (t, a) in listed})

	print("2.20 source: %s MapData.cpp at %s, %d assignments replayed" % (SOURCE_REPO, SOURCE_SHA[:8], count))
	print("\n%-4s %-22s %-12s %8s %8s %7s" % ("type", "name", "action", "ours_ms", "2.20_ms", "delta"))
	for t, kind, action, ms, ms_220 in sorted(changed):
		print("%-4d %-22s %-12s %8d %8d %+7d" % (t, kind, action, ms, ms_220, ms_220 - ms))
	print("\nframe counts that differ (NOT applied):")
	for t, kind, action, frames, frames_220 in count_diff:
		print("  %d %s %s: ours %d frames, 2.20 %d" % (t, kind, action, frames, frames_220))
	print("2.20 0 ms over a non-zero ours (kept, ambiguous):")
	for t, kind, action, ms in kept_zero:
		print("  %d %s %s: ours %d ms" % (t, kind, action, ms))
	print("2.20 clips ours does not list (not added):")
	for t, a, c in unlisted:
		print("  %d %s: 2.20 %d frames / %d ms" % (t, a, c[0] + 1, c[1]))
	print("2.20 quirks (replayed as written):")
	for q in quirks:
		print("  " + q)
	print("\nNPC types tabled in 2.20 and listed by ours: %d; cells changed %d, already equal %d" % (
		len(tabled_types), len(changed), same))
	print("types changed: %d; types already matching: %d" % (len({c[0] for c in changed}),
		len(tabled_types) - len({c[0] for c in changed})))
	print("added after 2.20 (kept): %d types: %s" % (len(later), later))

	if "--apply" in argv:
		if not changed:
			print("nothing to apply")
			return 0
		out = "\n".join(lines)
		json.loads(out)
		JSON_PATH.write_bytes(out.encode("utf-8"))
		print("wrote %s" % JSON_PATH)
		return 1 if verify(out) else 0
	return 0


if __name__ == "__main__":
	sys.exit(main(sys.argv[1:]))
