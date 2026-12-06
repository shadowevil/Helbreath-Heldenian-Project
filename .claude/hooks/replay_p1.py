"""Read-only replay of rule P1 (classify) over the project's transcripts, plus a scan of the ticket store.

Usage: python -X utf8 replay_p1.py [--fired] [--silent] [--tree] [--areas=client,server,shared] [--limit N] [--show F003,S010]
Calls are de-duplicated by tool_use id (a subagent's calls can appear in more than one file).
The ticket store is read AS IT IS NOW, not as it was at the call: a bot ticket filed after a feature
was closed makes the feature look covered, and a ticket later re-tagged changes class. So the hit count
measures detection on today's store. --tree scans every stored ticket as if it were being closed
(feature + client|server, no blocking bot ticket) and lists the backlog. Writes nothing.
"""
import collections
import glob
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from rules.execute import p1_bot_support as p1  # noqa: E402

for _a in sys.argv:
    if _a.startswith("--areas="):
        p1.AREA_TAGS = tuple(_a.split("=",1)[1].split(","))

D = r"C:\Users\ShadowEvil\.claude\projects\C--Users-ShadowEvil-source-Helbreath-Heldenian-Project"
ROOT = "C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project"
TOOLS = ("Bash", "PowerShell", "mcp__terminal__run_in_terminal", "Monitor")
SINCE = "2026-12-06"
CAND = re.compile(r"(tickets|author)\.py\s+(--json\s+)?(new|set)\b", re.I)


def read_file(path):
    try:
        with open(path, "rb") as fh:
            return fh.read().decode("utf-8", "replace")
    except Exception:
        return None


def files():
    return [(f, False) for f in glob.glob(os.path.join(D, "*.jsonl"))] + \
        [(f, True) for f in glob.glob(os.path.join(D, "*", "subagents", "*.jsonl"))]


def calls():
    seen = set()
    for f, sub in files():
        for ln in open(f, encoding="utf-8", errors="replace"):
            if "tool_use" not in ln:
                continue
            try:
                o = json.loads(ln)
            except ValueError:
                continue
            cont = (o.get("message") or {}).get("content")
            if not isinstance(cont, list):
                continue
            for b in cont:
                if not (isinstance(b, dict) and b.get("type") == "tool_use" and b.get("name") in TOOLS):
                    continue
                if b.get("id") in seen:
                    continue
                seen.add(b.get("id"))
                cmd = (b.get("input") or {}).get("command")
                if isinstance(cmd, str):
                    yield os.path.basename(f), sub, b["name"], cmd, o.get("timestamp") or ""


def tree():
    by_id, _ = p1._tag_map(read_file, ROOT)
    n_feat, rows = 0, []
    for f in sorted(glob.glob(ROOT + "/.claude/tickets/HH-*.json")):
        t = json.loads(read_file(f))
        names = p1._names(t.get("tags") or [], by_id)
        if p1.FEATURE_TAG not in names or not any(a in names for a in p1.AREA_TAGS):
            continue
        n_feat += 1
        o = {"id": t["id"], "tags": None, "add_tag": [], "remove_tag": [], "blocked_by": [], "status": "done"}
        hit = p1._judge_set(o, read_file, ROOT)
        rows.append((t["id"], t["status"], bool(hit), t["summary"][:90]))
    print("tickets tagged feature + (%s): %d; without a bot blocker/exemption: %d" % ("|".join(p1.AREA_TAGS), 
        n_feat, sum(1 for r in rows if r[2])))
    by = collections.Counter((r[1], r[2]) for r in rows)
    print("by (status, would fire at close): %s" % dict(by))
    if "--tree" in sys.argv:
        for r in rows:
            if r[2]:
                print("%s %-12s %s" % (r[0], r[1], r[3]))


def main():
    lim = 300
    if "--limit" in sys.argv:
        lim = int(sys.argv[sys.argv.index("--limit") + 1])
    total, cands = collections.Counter(), collections.Counter()
    kinds, since = collections.Counter(), collections.Counter()
    fired, silent = {}, {}
    for f, sub, tool, cmd, ts in calls():
        who = "sub" if sub else "main"
        total[who] += 1
        key = re.sub(r"\s+", " ", cmd)
        if not p1.PREFILTER.search(cmd):
            continue
        fs = p1.classify(cmd, tool == "PowerShell", cwd=ROOT, root=ROOT, read_file=read_file)
        if fs:
            for x in fs:
                kinds[x["kind"]] += 1
            if ts[:10] >= SINCE:
                since["fired"] += 1
            e = fired.setdefault(key, {"n": 0, "who": set(), "kind": fs[0]["kind"], "ticket": fs[0]["ticket"], "ts": ts})
            e["n"] += 1
            e["who"].add(who)
        elif CAND.search(cmd):
            cands[who] += 1
            e = silent.setdefault(key, {"n": 0, "who": set(), "ts": ts})
            e["n"] += 1
            e["who"].add(who)
    print("shell calls (dedup by tool_use id): main %d, sub %d" % (total["main"], total["sub"]))
    print("ticket new/set calls that did not fire: %s; findings by kind: %s" % (dict(cands), dict(kinds)))
    print("distinct fired commands: %d (distinct kind+ticket: %d); distinct silent new/set: %d"
          % (len(fired), len({(e['kind'], e['ticket'] or k) for k, e in fired.items()}), len(silent)))
    print("since %s: fired %d" % (SINCE, since["fired"]))
    fl = sorted(fired.items(), key=lambda kv: (kv[1]["kind"], kv[1]["ticket"]))
    if "--show" in sys.argv:
        want = set(sys.argv[sys.argv.index("--show") + 1].split(","))
        for i, (k, e) in enumerate(fl):
            if "F%03d" % i in want:
                print("==== F%03d %s %s\n%s" % (i, e["kind"], e["ticket"], k[:2500]))
        for i, (k, e) in enumerate(silent.items()):
            if "S%03d" % i in want:
                print("==== S%03d\n%s" % (i, k[:2500]))
    if "--fired" in sys.argv:
        print("--- fired (distinct) ---")
        for i, (k, e) in enumerate(fl):
            print("F%03d %-5s %-8s %s n=%d %s | %s" % (i, e["kind"], e["ticket"], "/".join(sorted(e["who"])), e["n"], e["ts"][:10], k[:lim]))
    if "--silent" in sys.argv:
        print("--- silent new/set (distinct) ---")
        for i, (k, e) in enumerate(silent.items()):
            print("S%03d %s n=%d | %s" % (i, "/".join(sorted(e["who"])), e["n"], k[:lim]))
    tree()


if __name__ == "__main__":
    main()
