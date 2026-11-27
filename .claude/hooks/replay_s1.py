"""Read-only replay of rule S1's command layer (classify) over the project's transcripts.

Usage: python -X utf8 replay_s1.py [--fired] [--missed] [--limit N]
Calls are de-duplicated by tool_use id (a subagent's calls can appear in more than one file).
"sub" means the call sits in a subagents/ transcript (the live hook uses the event's agent_id).
The process-count half cannot be replayed (the old process table is gone). Writes nothing.
"""
import collections
import glob
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from rules.execute import s1_one_server_coordinator as s1  # noqa: E402

D = r"C:\Users\ShadowEvil\.claude\projects\C--Users-ShadowEvil-source-Helbreath-Heldenian-Project"
TOOLS = ("Bash", "PowerShell", "mcp__terminal__run_in_terminal", "Monitor")
# A broad net for recall: names a server binary or a launcher-looking script, and has a run-ish shape.
CAND = re.compile(r"(server\.exe|helbreathserver|run_linux|linux_run|run_server|start_server)", re.I)
RUNISH = re.compile(r"Start-Process|\bstart\b|\./|\.\\|&\s*[\"'$A-Za-z]|\bwsl\b|\bgdb\b|nohup|\.sh\b|Popen", re.I)


def files():
    return [(f, False) for f in glob.glob(os.path.join(D, "*.jsonl"))] + \
        [(f, True) for f in glob.glob(os.path.join(D, "*", "subagents", "*.jsonl"))]


def write_index():
    """{abs path lower: [(timestamp, content)]} from every Write call in the transcripts."""
    idx = collections.defaultdict(list)
    for f, _sub in files():
        for ln in open(f, encoding="utf-8", errors="replace"):
            if '"Write"' not in ln:
                continue
            try:
                o = json.loads(ln)
            except ValueError:
                continue
            for b in (o.get("message") or {}).get("content") or []:
                if isinstance(b, dict) and b.get("type") == "tool_use" and b.get("name") == "Write":
                    p = s1.resolve((b.get("input") or {}).get("file_path") or "", o.get("cwd") or "")
                    if p:
                        idx[p.lower()].append((o.get("timestamp") or "", b["input"].get("content") or ""))
    for v in idx.values():
        v.sort(key=lambda t: t[0])
    return idx


def reader(idx, ts, stats):
    def read(path):
        best = None
        for t, c in idx.get(path.lower(), []):
            if t <= ts:
                best = c
        if best is not None:
            stats["transcript"] += 1
            return best
        try:
            if path.lower().startswith(ROOT.lower() + "/") and os.path.getsize(path) <= 256 * 1024:
                with open(path, "rb") as fh:
                    stats["disk"] += 1
                    return fh.read().decode("utf-8", "replace")
        except OSError:
            pass
        stats["none"] += 1
        return None
    return read


ROOT = "C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project"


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
    lim = 400
    if "--limit" in sys.argv:
        lim = int(sys.argv[sys.argv.index("--limit") + 1])
    total = collections.Counter()
    hits = collections.Counter()
    kinds = collections.Counter()
    fired, missed = {}, {}
    trans = set()
    bodies = "--no-bodies" not in sys.argv
    idx = write_index() if bodies else {}
    stats = collections.Counter()
    for f, sub, tool, cmd, ts, cwd in calls():
        who = "sub" if sub else "main"
        total[who] += 1
        c = s1.classify(cmd, tool == "PowerShell", read_script=reader(idx, ts, stats) if bodies else None, cwd=cwd)
        key = re.sub(r"\s+", " ", cmd)
        if c:
            hits[(who, c["best"])] += 1
            kinds[(who, c["findings"][0]["kind"])] += 1
            trans.add(f)
            e = fired.setdefault(key, {"n": 0, "who": set(), "best": c["best"], "kind": c["findings"][0]["kind"],
                                       "stops": c["stops_first"], "ts": ts,
                                       "via": c["findings"][0].get("via", "")})
            e["n"] += 1
            e["who"].add(who)
        elif CAND.search(cmd) and RUNISH.search(cmd):
            e = missed.setdefault(key, {"n": 0, "who": set()})
            e["n"] += 1
            e["who"].add(who)
    print("shell calls (dedup by tool_use id): main %d, sub %d" % (total["main"], total["sub"]))
    print("fired calls by who/confidence: %s" % dict(sorted(hits.items())))
    print("fired calls by who/first kind: %s" % dict(sorted(kinds.items())))
    print("distinct fired commands: %d in %d transcripts; distinct unfired candidates: %d"
          % (len(fired), len(trans), len(missed)))
    print("main-session fired with stops_first: %d distinct" % sum(1 for e in fired.values() if "main" in e["who"] and e["stops"]))
    print("script bodies read: from transcript Writes %d, from disk %d, not found %d"
          % (stats["transcript"], stats["disk"], stats["none"]))
    if "--show" in sys.argv:                     # --show F003,M042: print those entries in full
        want = set(sys.argv[sys.argv.index("--show") + 1].split(","))
        fl = sorted(fired.items(), key=lambda kv: (kv[1]["best"], kv[1]["kind"]))
        for i, (k, e) in enumerate(fl):
            if "F%03d" % i in want:
                print("==== F%03d %s %s\n%s" % (i, e["kind"], "/".join(sorted(e["who"])), k[:2500]))
        for i, (k, e) in enumerate(missed.items()):
            if "M%03d" % i in want:
                print("==== M%03d %s\n%s" % (i, "/".join(sorted(e["who"])), k[:2500]))
        return
    if "--fired" in sys.argv:
        print("--- fired (distinct) ---")
        for i, (k, e) in enumerate(sorted(fired.items(), key=lambda kv: (kv[1]["best"], kv[1]["kind"]))):
            print("F%03d %-6s %-21s %s n=%d stops=%s %s via=%s | %s" % (
                i, e["best"], e["kind"], "/".join(sorted(e["who"])), e["n"], int(e["stops"]), e["ts"][:10],
                e["via"], k[:lim]))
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
