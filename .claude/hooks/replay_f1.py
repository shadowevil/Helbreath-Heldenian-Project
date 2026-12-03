"""Read-only replay of rule F1 over the project's transcripts.

Usage: python -X utf8 replay_f1.py [--show N]
Runs the shipped classify() on every Write/Edit/MultiEdit tool_use that touches a covered file.
A Write's original text is not in the tool_use (only in its result), so a Write is classified with
old = '' (an upper bound: a rewrite that kept an old use would count). Prints every hit's added
lines for hand-checking. Writes nothing.
"""
import glob
import json
import os
import sys
import collections

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from hooklib import paths  # noqa: E402
from rules.write import f1_no_nearest_scaling as f1  # noqa: E402

D = r"C:\Users\ShadowEvil\.claude\projects\C--Users-ShadowEvil-source-Helbreath-Heldenian-Project"
ROOT = "C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project"


def pairs(name, tin):
    if name == "Write":
        return [(tin.get("content") or "", "")]
    edits = tin.get("edits") if name == "MultiEdit" else [tin]
    return [(e.get("new_string") or "", e.get("old_string") or "") for e in edits or [] if isinstance(e, dict)]


def added_lines(ps):
    out = []
    for new, old in ps:
        old_t = set(f1.tokens(old))
        for ln in new.splitlines():
            if any(t not in old_t for t in f1.tokens(ln)):
                out.append(ln.strip()[:150])
    return out


def main():
    show = int(sys.argv[sys.argv.index("--show") + 1]) if "--show" in sys.argv else 40
    files = glob.glob(os.path.join(D, "*.jsonl")) + glob.glob(os.path.join(D, "*", "subagents", "*.jsonl"))
    n_files = n_scan = n_cov = n_word = 0
    hits = []
    by = collections.Counter()
    kinds = collections.Counter()
    for f in files:
        n_files += 1
        for ln in open(f, encoding="utf-8", errors="replace"):
            if '"tool_use"' not in ln:
                continue
            try:
                o = json.loads(ln)
            except ValueError:
                continue
            cont = (o.get("message") or {}).get("content")
            if not isinstance(cont, list):
                continue
            for b in cont:
                if not (isinstance(b, dict) and b.get("type") == "tool_use"
                        and b.get("name") in ("Write", "Edit", "MultiEdit")):
                    continue
                tin = b.get("input") or {}
                rel = paths.rel_to_root(tin.get("file_path") or "", ROOT)
                n_scan += 1
                if not f1.applies(rel):
                    continue
                n_cov += 1
                ps = pairs(b["name"], tin)
                if any("nearest" in n.lower() or "smooth" in n.lower() for n, _ in ps):
                    n_word += 1
                hit = f1.classify(rel, ps)
                if hit:
                    by[b["name"]] += 1
                    kinds.update(hit["kinds"])
                    hits.append((os.path.basename(f), b["name"], hit, added_lines(ps)))
    print("transcripts: %d; Write/Edit/MultiEdit calls: %d; on covered files: %d" % (n_files, n_scan, n_cov))
    print("covered calls whose new text mentions nearest or smooth at all (incl. comments/strings): %d" % n_word)
    print("HITS: %d  by tool: %s  by kind: %s  distinct transcripts: %d  distinct paths: %d" % (
        len(hits), dict(by), dict(kinds), len({h[0] for h in hits}), len({h[2]["path"] for h in hits})))
    for f, tool, h, lines in hits[:show]:
        print("  %s %s %s n=%d kinds=%s" % (f[:8], tool, h["path"], h["n_added"], h["kinds"]))
        for l in lines[:3]:
            print("      + %s" % l.encode("ascii", "replace").decode("ascii"))


if __name__ == "__main__":
    main()
