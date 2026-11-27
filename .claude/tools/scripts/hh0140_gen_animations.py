"""HH-0140: generate the animation data from the code it replaces.

Reads (never writes) the SOURCE_REV versions of:
  sources/client/map_data.cpp              - CMapData constructor, the NPC m_stFrame table
  sources/dependencies/shared/entity/owner_type.h
  sources/dependencies/shared/game/action/action_def.h - player rows (what PlayerAnim read)
and, through hh0140_frame_events.py, the per-frame sound and effect switches of object_frame_counter at
hh0140_frame_events.EVENT_REV (round 2: the frame events). The events are proved against the old switches by
hh0140_frame_events.py; the C++ handlers in fire_frame_event were matched to its patterns by hand, not by a tool.

Writes:
  staged/client/contents/animations.json   - the data the client loads
  sources/client/animation/legacy_frame_table.cpp - the old NPC table and every clip's frame events: the built-in
                                                    clips when animations.json cannot be loaded, and the Debug
                                                    compare at load

--check: regenerate in memory and compare with the files on disk (exit 1 on any difference).
Since b1968d99 (HH-0173, d-052) the NPC frame times on disk are retuned, so --check reports both files as differing
and running this script would undo that retune. The NPC frame times now follow the official 2.20 client (d-061); the
check for that is hh0140_match_220.py --dry-run.
The JSON is also re-read and every cell and its events compared with the replayed tables (an independent decode).
"""
import json
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import hh0140_frame_events as frame_events  # noqa: E402

REPO = Path(__file__).resolve().parents[3]
# The last commit with the old constructor table (before HH-0140 round 1), so the proof still runs after commit
SOURCE_REV = "ed38569e"
JSON_OUT = REPO / "staged" / "client" / "contents" / "animations.json"
CPP_OUT = REPO / "sources" / "client" / "animation" / "legacy_frame_table.cpp"

TOTAL_CHARACTERS = 120
TOTAL_ACTION = 15
ACTIONS = {  # Type id -> data name
	0: "stop", 1: "move", 2: "run", 3: "attack", 4: "magic", 5: "get_item",
	6: "damage", 7: "damage_move", 8: "attack_move", 10: "dying",
}
TYPE_IDS = {"stop": 0, "Move": 1, "Run": 2, "Attack": 3, "Magic": 4, "GetItem": 5,
	"Damage": 6, "DamageMove": 7, "AttackMove": 8, "Dying": 10, "NullAction": 100}
TYPE_NAMES = {v: k for k, v in TYPE_IDS.items()}
# Players split by the sounds that differ (critical, damage and dying cries).
PLAYER_KINDS = (("player_male", [1, 2, 3]), ("player_female", [4, 5, 6]))


def git_show(rel):
	out = subprocess.run(["git", "-C", str(REPO), "show", SOURCE_REV + ":" + rel], capture_output=True, check=True)
	return out.stdout.decode("utf-8-sig")


def snake(name):
	s = re.sub(r"(?<=[a-z0-9])(?=[A-Z])", "_", name)
	s = re.sub(r"(?<=[A-Z])(?=[A-Z][a-z])", "_", s)
	return s.lower()


def owner_types():
	ids = {}
	for m in re.finditer(r"constexpr short (\w+) = (\d+);", git_show("sources/dependencies/shared/entity/owner_type.h")):
		ids[m.group(1)] = int(m.group(2))
	return ids


def constructor_lines():
	src = git_show("sources/client/map_data.cpp").splitlines()
	start = next(i for i, l in enumerate(src) if l.startswith("CMapData::CMapData("))
	end = next(i for i in range(start, len(src)) if src[i] == "}")
	return src[start:end + 1]


ASSIGN = re.compile(r"^\s*m_stFrame\[(hb::shared::owner::(\w+)|(\d+))\]\[Type::(\w+)\]\.(m_sMaxFrame|m_sFrameTime) = (\d+(?:\s*\+\s*\d+)*);\s*$")


def replay(lines, owners):
	"""The NPC table exactly as the constructor leaves it (unset cells 0); players are not part of it."""
	cells = [[[0, 0] for _ in range(TOTAL_ACTION)] for _ in range(TOTAL_CHARACTERS)]
	for t in range(TOTAL_CHARACTERS):
		cells[t][1][0] = 7  # for (i = 0; i < TotalCharacters; i++) m_stFrame[i][Type::Move].m_sMaxFrame = 7;
	assigns = []
	for l in lines:
		if "m_stFrame[" not in l or l.lstrip().startswith("m_stFrame[i]"):
			continue  # the loops: Move max 7 for all (above); players 1-6 are not read (players use action_defs)
		m = ASSIGN.match(l)
		if not m:
			raise SystemExit("unparsed table line: " + l.strip())
		t = owners[m.group(2)] if m.group(2) else int(m.group(3))
		a = TYPE_IDS[m.group(4)]
		value = sum(int(p) for p in m.group(6).split("+"))
		cells[t][a][0 if m.group(5) == "m_sMaxFrame" else 1] = value
		assigns.append(l.strip())
	return cells, assigns


def player_rows():
	rows = {}
	for m in re.finditer(r"\{ Type::(\w+),\s+(\d+),\s+(\d+),\s+(true|false),", git_show("sources/dependencies/shared/game/action/action_def.h")):
		if m.group(1) == "NullAction":
			continue
		rows[TYPE_IDS[m.group(1)]] = (int(m.group(2)), int(m.group(3)), m.group(4) == "true")
	return rows


def clip_cells(cells, players):
	"""{(owner_type, action): (max_frame, frame_ms)} of every clip the data lists."""
	clips = {}
	for t in range(TOTAL_CHARACTERS):
		for a in ACTIONS:
			if 1 <= t <= 6:
				if a in players:
					clips[(t, a)] = players[a][:2]
			elif cells[t][a] != [0, 0]:
				clips[(t, a)] = tuple(cells[t][a])
	return clips


def clip_line(name, max_frame, frame_ms, loop=False, events=()):
	d = {"frames": max_frame + 1, "frame_ms": frame_ms}
	if loop:
		d["loop"] = True
	if events:
		d["events"] = [{"frame": f, "name": n, "value": v} for f, n, v in events]
	return '\t\t\t\t"%s": %s' % (name, json.dumps(d, separators=(", ", ": ")))


def kind_block(name, types, clips):
	body = ",\n".join(clips)
	return ('\t\t{\n\t\t\t"name": "%s",\n\t\t\t"owner_types": %s,\n\t\t\t"actions": {\n%s\n\t\t\t}\n\t\t}'
		% (name, json.dumps(types, separators=(", ", ": ")), body))


def build_json(cells, owners, players, events):
	names = {v: k for k, v in owners.items() if v >= 10}
	kinds = []
	for kind_name, types in PLAYER_KINDS:
		for t in types[1:]:
			if any(events.get((t, a)) != events.get((types[0], a)) for a in players):
				raise SystemExit("player owner types %s do not share their frame events" % types)
		kinds.append(kind_block(kind_name, types,
			[clip_line(ACTIONS[a], *players[a], events=events.get((types[0], a), ())) for a in sorted(players)]))
	kinds.append(kind_block("default", [], [clip_line("move", 7, 0)]))
	for t in range(TOTAL_CHARACTERS):
		if 1 <= t <= 6:
			continue
		clips = [clip_line(ACTIONS[a], c[0], c[1], events=events.get((t, a), ()))
			for a, c in enumerate(cells[t]) if c != [0, 0] and a in ACTIONS]
		if all(c == ([7, 0] if a == 1 else [0, 0]) for a, c in enumerate(cells[t])) and \
				not any(events.get((t, a)) for a in ACTIONS):
			continue  # same as the default kind
		kinds.append(kind_block(names.get(t, "type_%d" % t), [t], clips))
	head = ('{\n'
		'\t"_about": "Animation clips per entity kind (HH-0140, d-042). Generated from the tables it replaced: players from '
		'shared action_defs, NPCs from the CMapData m_stFrame constructor, events from the object_frame_counter switches. '
		'frames = frame count (last index + 1); frame_ms = base ms per frame before frozen/attack delay; loop defaults '
		'to false (every action is one-shot today); events = [{frame, name, value}], fired once for every frame the clip '
		'crosses (frame = frames fires as the clip finishes); names are the dispatcher\'s (CMapData::fire_frame_event); '
		'an unknown name is dropped with a warning. Owner types no kind lists use the kind named default; player types no '
		'kind lists keep the built-in player clips. An action a kind does not list has 0 frames and 0 ms: an NPC never '
		'advances it, a player plays stop instead (with no events). An action listed with frames or frame_ms out of range, '
		'or a player action with more than one frame at 0 ms, keeps the built-in clip, with a warning.",\n'
		'\t"schema_version": 1,\n'
		'\t"kinds": [\n')
	return head + ",\n".join(kinds) + "\n\t]\n}\n"


def renamed(assign):
	"""The constructor line with the struct rule's names: m_stFrame -> frames, m_sMaxFrame / m_sFrameTime -> max_frame / frame_time."""
	return (assign.replace("m_stFrame[", "frames[").replace(".m_sMaxFrame", ".max_frame")
		.replace(".m_sFrameTime", ".frame_time"))


def build_cpp(assigns, events):
	body = "\n".join("\t" + renamed(a) for a in assigns)
	rows = []
	for (t, a), cell in sorted(events.items()):
		for f, n, v in cell:
			rows.append('\t\t{ %d, Type::%s, %d, "%s", %d },' % (t, TYPE_NAMES[a], f, n, v))
	return ("""// legacy_frame_table.cpp: the NPC frame table and the frame events animations.json replaced (HH-0140).
//
// The assignments are the CMapData constructor's, in order, with only the names changed (generated by
// .claude/tools/scripts/hh0140_gen_animations.py from map_data.cpp at the commit before HH-0140). The frame events are
// the per-frame sound and effect switches object_frame_counter held, decoded by hh0140_frame_events.py.
// The clip library starts from these tables, so a missing or malformed animations.json still animates NPCs and plays
// their sounds; Debug builds also compare every cell of the loaded data against them.

#include "animation_data.h"

#include "owner_type.h"
#include "action_id.h"

namespace hb::client::animation
{

using namespace hb::shared::action;

void fill_legacy_frame_table(legacy_frame_table& frames)
{
	for (auto& kind : frames)
	{
		for (legacy_frame_cell& cell : kind)
		{
			cell = {};
		}
	}
	for (int i = 0; i < hb::client::config::TotalCharacters; i++)
	{
		frames[i][Type::Move].max_frame = 7;
	}

%s
}

std::span<const legacy_frame_event> legacy_frame_events()
{
	static constexpr legacy_frame_event events[] = {
%s
	};
	return events;
}

} // namespace hb::client::animation
""" % (body, "\n".join(rows))).replace("\n", "\r\n")


def decode_check(text, cells, players, events):
	"""Independent decode: parse the JSON and compare every cell and its events with the replayed tables."""
	root = json.loads(text)
	by_type = {}
	default = None
	for k in root["kinds"]:
		if k["name"] == "default":
			default = k
		for t in k["owner_types"]:
			by_type[t] = k
	bad = 0
	for t in range(TOTAL_CHARACTERS):
		k = by_type.get(t, default)
		for a in range(TOTAL_ACTION):
			c = k["actions"].get(ACTIONS.get(a, ""), None)
			got = [c["frames"] - 1, c["frame_ms"]] if c else [0, 0]
			got_events = [(e["frame"], e["name"], e["value"]) for e in c.get("events", [])] if c else []
			if 1 <= t <= 6:
				want = list(players[a][:2]) if a in players else [0, 0]
			else:
				want = cells[t][a] if a in ACTIONS else [0, 0]
			want_events = events.get((t, a), [])
			if got != want or got_events != want_events:
				print("MISMATCH type %d action %d: data %s %s, old %s %s" % (t, a, got, got_events, want, want_events))
				bad += 1
	return bad


def main():
	owners = owner_types()
	cells, assigns = replay(constructor_lines(), owners)
	players = player_rows()
	events, report = frame_events.build(clip_cells(cells, players))
	text = build_json(cells, owners, players, events)
	cpp = build_cpp(assigns, events)
	bad = decode_check(text, cells, players, events)
	print("assignments replayed: %d, player rows: %d, cell mismatches: %d" % (len(assigns), len(players), bad))
	print("frame events: %d on %d clips (%d on the finish step of Dying); %d sound/effect calls in the switches, %d "
		"of them dead (no clip plays that owner type and action); not frame-keyed (stay in code): %d clips; "
		"finish-step effects of entities removed outside the view, dropped: %d" % (
		sum(len(c) for c in events.values()), len(events), report["finish_events"], report["calls"],
		len(report["dead_lines"]), len(report["stays_in_code"]), len(report["finish_dropped"])))
	if "--verbose" in sys.argv:
		print("  dead calls, map_data.cpp at %s lines: %s" % (frame_events.EVENT_REV, report["dead_lines"]))
		for owner, action, frame, got in report["finish_dropped"]:
			print("  dropped: owner type %d %s finish frame %d: %s" % (owner, action, frame, got))
	if "--check" in sys.argv:
		same_json = JSON_OUT.read_text(encoding="utf-8") == text
		same_cpp = CPP_OUT.read_bytes().decode("utf-8") == cpp
		print("animations.json matches: %s, legacy_frame_table.cpp matches: %s" % (same_json, same_cpp))
		return 0 if (same_json and same_cpp and bad == 0) else 1
	if bad:
		return 1
	JSON_OUT.write_text(text, encoding="utf-8", newline="\n")
	CPP_OUT.parent.mkdir(parents=True, exist_ok=True)
	CPP_OUT.write_bytes(cpp.encode("utf-8"))
	print("wrote %s and %s" % (JSON_OUT, CPP_OUT))
	return 0


if __name__ == "__main__":
	sys.exit(main())
