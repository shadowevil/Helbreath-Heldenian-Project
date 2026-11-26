"""HH-0140 round 1: generate the animation data from the code it replaces.

Reads (never writes) the SOURCE_REV versions of:
  sources/client/map_data.cpp              - CMapData constructor, the NPC m_stFrame table
  sources/dependencies/shared/entity/owner_type.h
  sources/dependencies/shared/game/action/action_def.h - player rows (what PlayerAnim read)

Writes:
  staged/client/contents/animations.json   - the data the client loads
  sources/client/animation/legacy_frame_table.cpp - the old NPC table: built-in clips when animations.json
                                                    cannot be loaded, and the Debug compare at load

--check: regenerate in memory and compare with the files on disk (exit 1 on any difference).
The JSON is also re-read and every cell compared with the replayed table (an independent decode).
"""
import json
import re
import subprocess
import sys
from pathlib import Path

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


def clip_line(name, max_frame, frame_ms, loop=False):
	d = {"frames": max_frame + 1, "frame_ms": frame_ms}
	if loop:
		d["loop"] = True
	return '\t\t\t\t"%s": %s' % (name, json.dumps(d, separators=(", ", ": ")))


def kind_block(name, types, clips):
	body = ",\n".join(clips)
	return ('\t\t{\n\t\t\t"name": "%s",\n\t\t\t"owner_types": %s,\n\t\t\t"actions": {\n%s\n\t\t\t}\n\t\t}'
		% (name, json.dumps(types, separators=(", ", ": ")), body))


def build_json(cells, owners, players):
	names = {v: snake(k) for k, v in owners.items() if v >= 10}
	kinds = []
	kinds.append(kind_block("player", [1, 2, 3, 4, 5, 6],
		[clip_line(ACTIONS[a], *players[a]) for a in sorted(players)]))
	kinds.append(kind_block("default", [], [clip_line("move", 7, 0)]))
	for t in range(TOTAL_CHARACTERS):
		if 1 <= t <= 6:
			continue
		clips = [clip_line(ACTIONS[a], c[0], c[1]) for a, c in enumerate(cells[t]) if c != [0, 0] and a in ACTIONS]
		if all(c == ([7, 0] if a == 1 else [0, 0]) for a, c in enumerate(cells[t])):
			continue  # same as the default kind
		kinds.append(kind_block(names.get(t, "type_%d" % t), [t], clips))
	head = ('{\n'
		'\t"_about": "Animation clips per entity kind (HH-0140, d-042). Generated from the tables it replaced: players from '
		'shared action_defs, NPCs from the CMapData m_stFrame constructor. frames = frame count (last index + 1); frame_ms = '
		'base ms per frame before haste/frozen/attack delay; loop defaults to false (every action is one-shot today); events '
		'(round 2) is a list of {frame, name, value}. An action a kind does not list has 0 frames and 0 ms and never '
		'advances. Owner types no kind lists use the kind named default.",\n'
		'\t"schema_version": 1,\n'
		'\t"kinds": [\n')
	return head + ",\n".join(kinds) + "\n\t]\n}\n"


def renamed(assign):
	"""The constructor line with the struct rule's names: m_stFrame -> frames, m_sMaxFrame / m_sFrameTime -> max_frame / frame_time."""
	return (assign.replace("m_stFrame[", "frames[").replace(".m_sMaxFrame", ".max_frame")
		.replace(".m_sFrameTime", ".frame_time"))


def build_cpp(assigns):
	body = "\n".join("\t" + renamed(a) for a in assigns)
	return ("""// legacy_frame_table.cpp: the NPC frame table animations.json replaced (HH-0140).
//
// The assignments are the CMapData constructor's, in order, with only the names changed (generated by
// .claude/tools/scripts/hh0140_gen_animations.py from map_data.cpp at the commit before HH-0140).
// The clip library starts from this table, so a missing or malformed animations.json still animates NPCs; Debug
// builds also compare every NPC cell of the loaded data against it.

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

} // namespace hb::client::animation
""" % body).replace("\n", "\r\n")


def decode_check(text, cells, players):
	"""Independent decode: parse the JSON and compare every cell with the replayed table."""
	root = json.loads(text)
	by_type = {}
	default = None
	for k in root["kinds"]:
		if k["name"] == "default":
			default = k
		for t in k["owner_types"]:
			by_type[t] = k
	ids = {v: k for k, v in ACTIONS.items()}
	bad = 0
	for t in range(TOTAL_CHARACTERS):
		k = by_type.get(t, default)
		for a in range(TOTAL_ACTION):
			c = k["actions"].get(ACTIONS.get(a, ""), None)
			got = [c["frames"] - 1, c["frame_ms"]] if c else [0, 0]
			if 1 <= t <= 6:
				want = list(players[a][:2]) if a in players else [0, 0]
			else:
				want = cells[t][a] if a in ACTIONS else [0, 0]
			if got != want:
				print("MISMATCH type %d action %d: data %s, old %s" % (t, a, got, want))
				bad += 1
	return bad


def main():
	owners = owner_types()
	cells, assigns = replay(constructor_lines(), owners)
	players = player_rows()
	text = build_json(cells, owners, players)
	cpp = build_cpp(assigns)
	bad = decode_check(text, cells, players)
	print("assignments replayed: %d, player rows: %d, cell mismatches: %d" % (len(assigns), len(players), bad))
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
