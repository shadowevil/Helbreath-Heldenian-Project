"""Read-only replay of rule L1 (classify) over the project's transcripts.

Usage: python -X utf8 replay_l1.py [--fired] [--missed] [--wrapped] [--limit N] [--show F003,M012]
Calls are de-duplicated by tool_use id (a subagent's calls can appear in more than one file).
"sub" means the call sits in a subagents/ transcript (the live hook uses the event's agent_id).
The rule is new (d-128, 2026-11-30): almost every historical build is unwrapped, so the hit count
measures detection precision, not violations. "since" counts calls from 2026-11-30 on.
Writes nothing.
"""
import collections
import glob
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from rules.execute import l1_build_slot as l1  # noqa: E402

D = r"C:\Users\ShadowEvil\.claude\projects\C--Users-ShadowEvil-source-Helbreath-Heldenian-Project"
TOOLS = ("Bash", "PowerShell", "mcp__terminal__run_in_terminal", "Monitor")
SINCE = "2026-11-30"
# A broad net for recall: names a build program anywhere in a call that did not fire.
CAND = re.compile(r"(build\.ps1|build_release|build_(server|client)_linux|msbuild|\bcmake\b|\bninja\b|\bmake\b|"
                  r"\bg\+\+|\bclang|\bcl\.exe|\bdevenv)", re.I)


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


def main():
    lim = 300
    if "--limit" in sys.argv:
        lim = int(sys.argv[sys.argv.index("--limit") + 1])
    total = collections.Counter()
    hits = collections.Counter()
    kinds = collections.Counter()
    since = collections.Counter()
    fired, missed, wrapped = {}, {}, {}
    for f, sub, tool, cmd, ts in calls():
        who = "sub" if sub else "main"
        total[who] += 1
        key = re.sub(r"\s+", " ", cmd)
        c = l1.classify(cmd, tool == "PowerShell")
        if c:
            hits[who] += 1
            for fd in c["findings"]:
                kinds[fd["kind"]] += 1
            if ts[:10] >= SINCE:
                since["fired"] += 1
            e = fired.setdefault(key, {"n": 0, "who": set(), "kind": c["findings"][0]["kind"], "ts": ts})
            e["n"] += 1
            e["who"].add(who)
        elif l1.SLOT_NAME in cmd and l1.PREFILTER.search(cmd):
            if ts[:10] >= SINCE:
                since["wrapped"] += 1
            e = wrapped.setdefault(key, {"n": 0, "who": set()})
            e["n"] += 1
            e["who"].add(who)
        elif CAND.search(cmd):
            e = missed.setdefault(key, {"n": 0, "who": set()})
            e["n"] += 1
            e["who"].add(who)
    print("shell calls (dedup by tool_use id): main %d, sub %d" % (total["main"], total["sub"]))
    print("fired calls by who: %s; findings by kind: %s" % (dict(hits), dict(kinds)))
    print("distinct fired commands: %d; distinct wrapped: %d; distinct unfired candidates: %d"
          % (len(fired), len(wrapped), len(missed)))
    print("since %s: fired %d, wrapped %d" % (SINCE, since["fired"], since["wrapped"]))
    fl = sorted(fired.items(), key=lambda kv: kv[1]["kind"])
    if "--show" in sys.argv:
        want = set(sys.argv[sys.argv.index("--show") + 1].split(","))
        for i, (k, e) in enumerate(fl):
            if "F%03d" % i in want:
                print("==== F%03d %s\n%s" % (i, e["kind"], k[:2500]))
        for i, (k, e) in enumerate(missed.items()):
            if "M%03d" % i in want:
                print("==== M%03d\n%s" % (i, k[:2500]))
        return
    if "--fired" in sys.argv:
        print("--- fired (distinct) ---")
        for i, (k, e) in enumerate(fl):
            print("F%03d %-12s %s n=%d %s | %s" % (i, e["kind"], "/".join(sorted(e["who"])), e["n"], e["ts"][:10], k[:lim]))
    if "--wrapped" in sys.argv:
        print("--- wrapped (distinct) ---")
        for k, e in wrapped.items():
            print("n=%d | %s" % (e["n"], k[:lim]))
    if "--missed" in sys.argv:
        print("--- unfired candidates (distinct) ---")
        for i, (k, e) in enumerate(missed.items()):
            print("M%03d %s n=%d | %s" % (i, "/".join(sorted(e["who"])), e["n"], k[:lim]))


if __name__ == "__main__":
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass
    main()
