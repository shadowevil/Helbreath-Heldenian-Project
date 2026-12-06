"""Read-only replay of rule M1 (classify) over the project's transcripts.

Usage: python -X utf8 replay_m1.py [--fired] [--silent] [--unresolved] [--limit N] [--show F003,S012]
Calls are de-duplicated by tool_use id (a subagent's calls can appear in more than one file).
"sub" means the call sits in a subagents/ transcript (the live hook uses the event's agent_id).
The event cwd is the transcript line's `cwd`. settings.json and scripts are read from the disk AS IT IS
NOW, not as it was at the call: a scratch directory pruned since then reads as no_settings, so the
no_settings and ok counts measure detection, not history; user_dir and cwd_unresolved do not depend on
the disk. Writes nothing.
"""
import collections
import glob
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from rules.execute import m1_client_windowed as m1  # noqa: E402
import client_guard  # noqa: E402

D = r"C:\Users\ShadowEvil\.claude\projects\C--Users-ShadowEvil-source-Helbreath-Heldenian-Project"
ROOT = "C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project"
TOOLS = ("Bash", "PowerShell", "mcp__terminal__run_in_terminal", "Monitor")
NAME = re.compile(r"game_x64_win", re.I)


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
                    yield os.path.basename(f), sub, b["name"], cmd, o.get("timestamp") or "", o.get("cwd") or ROOT


def main():
    lim = 300
    if "--limit" in sys.argv:
        lim = int(sys.argv[sys.argv.index("--limit") + 1])
    total = collections.Counter()
    status = collections.Counter()
    by_who = collections.Counter()
    fired, silent, unres, named = {}, {}, {}, {}
    n_calls_fired = collections.Counter()
    for f, sub, tool, cmd, ts, cwd in calls():
        who = "sub" if sub else "main"
        total[who] += 1
        key = re.sub(r"\s+", " ", cmd)
        c = m1.classify(cmd, tool == "PowerShell", cwd=cwd, root=ROOT, read_file=client_guard.read_text,
                        read_script=lambda p: client_guard.read_script(p, ROOT))
        if c:
            for l in c["launches"]:
                status[l["status"]] += 1
                by_who[(who, l["status"])] += 1
            row = m1.judge(c, sub)
            if row:
                n_calls_fired[who] += 1
                bucket = unres if not row["would_deny"] else fired
                e = bucket.setdefault(key, {"n": 0, "who": set(), "st": row["status"], "ts": ts, "dir": row["dir"], "mode": row["mode"]})
                e["n"] += 1
                e["who"].add(who)
            else:
                e = silent.setdefault(key, {"n": 0, "who": set(), "st": c["launches"][0]["status"], "ts": ts})
                e["n"] += 1
                e["who"].add(who)
        elif NAME.search(cmd):
            e = named.setdefault(key, {"n": 0, "who": set(), "ts": ts})
            e["n"] += 1
            e["who"].add(who)
    print("shell calls (dedup by tool_use id): main %d, sub %d" % (total["main"], total["sub"]))
    print("launches by status: %s" % dict(status))
    print("launches by (who, status): %s" % {"%s/%s" % k: v for k, v in sorted(by_who.items())})
    print("calls that would log: main %d, sub %d (would-deny commands distinct %d; unresolved/script distinct %d)"
          % (n_calls_fired["main"], n_calls_fired["sub"], len(fired), len(unres)))
    print("silent (launch fine) distinct: %d; commands naming the exe but no launch found, distinct: %d"
          % (len(silent), len(named)))
    fl = sorted(fired.items(), key=lambda kv: kv[1]["st"])
    ul = sorted(unres.items(), key=lambda kv: kv[1]["st"])
    sl = list(silent.items())
    nl = list(named.items())
    if "--show" in sys.argv:
        want = set(sys.argv[sys.argv.index("--show") + 1].split(","))
        for tag, lst in (("F", fl), ("U", ul), ("S", sl), ("N", nl)):
            for i, (k, e) in enumerate(lst):
                if "%s%03d" % (tag, i) in want:
                    print("==== %s%03d %s\n%s" % (tag, i, e.get("st", ""), k[:2500]))
        return
    for flag, tag, lst in (("--fired", "F", fl), ("--unresolved", "U", ul), ("--silent", "S", sl), ("--named", "N", nl)):
        if flag in sys.argv:
            print("--- %s (distinct) ---" % flag.strip("-"))
            for i, (k, e) in enumerate(lst):
                print("%s%03d %-14s %s n=%d %s | %s" % (tag, i, e.get("st", ""), "/".join(sorted(e["who"])), e["n"], e["ts"][:10], k[:lim]))


if __name__ == "__main__":
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass
    main()
