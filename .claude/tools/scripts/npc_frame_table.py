"""Per-owner-type NPC frame times (stop, move, attack) from each client MapData.cpp source, plus ours.
Read-only. Writes npc_frame_times_by_source.csv and .md next to this script."""
import collections
import csv
import json
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", "..", ".."))
SRC = os.path.join(HERE, "src")
SOURCES = ["3.51", "2.20-repo", "3.82", "base-efa485bb", "base-client", "community-client"]
ACTIONS = {"STOP": "stop", "MOVE": "move", "ATTACK": "attack"}

pat = re.compile(r"m_stFrame\[(\d+)\]\[(?:DEF_)?OBJECT(STOP|MOVE|ATTACK)\]\.m_sFrameTime\s*=\s*([^;]+);")


def evaluate(expr):
	expr = re.sub(r"//.*", "", expr).strip().replace("(uint16_t)", "")
	try:
		return int(eval(expr, {"__builtins__": {}}, {"restar": 20}))
	except Exception:
		return None


def parse(path):
	out = {}
	with open(path, encoding="latin-1") as f:
		for line in f:
			stripped = line.strip()
			if stripped.startswith("//"):
				continue
			m = pat.search(line)
			if m:
				out[(int(m.group(1)), ACTIONS[m.group(2)])] = evaluate(m.group(3))
	return out


data = {s: parse(os.path.join(SRC, s, "MapData.cpp")) for s in SOURCES}

anim = json.load(open(os.path.join(ROOT, "staged", "client", "contents", "animations.json"), encoding="utf-8"))
ours = {}
names = {}
for kind in anim["kinds"]:
	for t in kind.get("owner_types", []):
		names[t] = kind["name"]
		for a in ("stop", "move", "attack"):
			act = kind.get("actions", {}).get(a)
			if act and act.get("frame_ms") is not None:
				ours[(t, a)] = act["frame_ms"]

types = sorted({k[0] for s in data.values() for k in s if k[0] >= 7} | {k[0] for k in ours if k[0] >= 7})
cols = SOURCES + ["ours"]
rows = []
for action in ("move", "attack", "stop"):
	for t in types:
		vals = {s: data[s].get((t, action)) for s in SOURCES}
		vals["ours"] = ours.get((t, action))
		rows.append((action, t, names.get(t, ""), vals))

# normal = most common among the original sources (all but base-efa485bb, base-client, community-client = derived)
NORMAL_SRC = [s for s in SOURCES if s != "base-efa485bb"]
ORIGINAL = ["3.51", "2.20-repo", "3.82"]
ALLSRC = SOURCES


def mode(values):
	vs = [v for v in values if v is not None]
	if not vs:
		return None, 0, 0
	c = collections.Counter(vs)
	top, n = c.most_common(1)[0]
	return top, n, len(vs)


with open(os.path.join(HERE, "npc_frame_times_by_source.csv"), "w", newline="", encoding="utf-8") as f:
	w = csv.writer(f)
	w.writerow(["action", "owner_type", "kind"] + cols + ["normal_all_sources", "agree", "of", "normal_original(3.51,2.20,3.82)", "ours_matches_normal", "3.82_matches_normal"])
	for action, t, name, vals in rows:
		n_all, a_all, of_all = mode([vals[s] for s in NORMAL_SRC])
		n_org, a_org, of_org = mode([vals[s] for s in ORIGINAL])
		w.writerow([action, t, name] + ["" if vals[c] is None else vals[c] for c in cols]
			+ ["" if n_all is None else n_all, a_all, of_all, "" if n_org is None else n_org,
			"" if vals["ours"] is None or n_all is None else vals["ours"] == n_all,
			"" if vals["3.82"] is None or n_all is None else vals["3.82"] == n_all])

# summary for move
summ = collections.Counter()
detail = []
for action, t, name, vals in rows:
	if action != "move":
		continue
	n_all, a_all, of_all = mode([vals[s] for s in NORMAL_SRC])
	n_org, a_org, of_org = mode([vals[s] for s in ORIGINAL])
	if of_all == 0:
		continue
	summ["types"] += 1
	if a_all == of_all:
		summ["all_agree"] += 1
	if vals["ours"] is not None and vals["ours"] == n_all:
		summ["ours_match"] += 1
	if vals["3.82"] is not None and vals["3.82"] == n_all:
		summ["382_match"] += 1
	if vals["ours"] is not None and vals["3.82"] is not None and vals["ours"] == vals["3.82"]:
		summ["ours_eq_382"] += 1
	detail.append((t, name, vals, n_all, a_all, of_all))
print(dict(summ))
with open(os.path.join(HERE, "move_summary.txt"), "w", encoding="utf-8") as f:
	f.write("type kind | " + " | ".join(cols) + " | normal agree/of\n")
	for t, name, vals, n, a, of in detail:
		f.write("%d %s | %s | %s %d/%d\n" % (t, name, " | ".join(str(vals[c]) for c in cols), n, a, of))
print(open(os.path.join(HERE, "move_summary.txt"), encoding="utf-8").read())
