"""Read-only replay of rule K1 over the project's transcripts, and a scan of today's tree.

Usage: python -X utf8 replay_k1.py [--show N] [--seed K] [--tree]
Transcripts: runs the shipped classify() on every Write/Edit/MultiEdit tool_use on a covered file.
A Write's original text is not in the tool_use (only in its result), so a Write is classified with
old = '' (an upper bound: a rewrite that kept an existing clip counts). Writes and edits are reported
separately; --show prints a seeded random sample of hits per tool, with the clip lines, for
hand-checking. Hits are also listed by transcript so a hand check can open the context.
--tree: counts() per covered file in the working tree: where set_clip_area is called today, and
which files the rule would call unbalanced (the backlog and a sanity check of the convention).
Writes nothing.
"""
import collections
import glob
import json
import os
import random
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from hooklib import output, paths  # noqa: E402
from rules.write import k1_clip_balance as k1  # noqa: E402

D = r"C:\Users\ShadowEvil\.claude\projects\C--Users-ShadowEvil-source-Helbreath-Heldenian-Project"
ROOT = "C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project"
_CLIP_LINE = re.compile(r"clip_area|scoped_clip|clip_scope|clip_guard|clip_restore")


def pairs(name, tin):
    if name == "Write":
        return [(tin.get("content") or "", "")]
    edits = tin.get("edits") if name == "MultiEdit" else [tin]
    return [(e.get("new_string") or "", e.get("old_string") or "") for e in edits or [] if isinstance(e, dict)]


def show_args():
    a = sys.argv
    n = int(a[a.index("--show") + 1]) if "--show" in a else 8
    k = int(a[a.index("--seed") + 1]) if "--seed" in a else 1
    return n, k


def p(s):
    print(output.ascii_text(s))


def scan_tree():
    n_files = 0
    callers = []
    for dp, dn, fn in os.walk(os.path.join(ROOT, "sources")):
        for f in fn:
            full = os.path.join(dp, f)
            rel = paths.rel_to_root(full, ROOT)
            if not k1.applies(rel):
                continue
            n_files += 1
            try:
                text = open(full, encoding="utf-8", errors="replace").read()
            except OSError:
                continue
            s, g, raii = k1.counts(text)
            if s or g or raii:
                hit = k1.classify(rel, [(text, "")])
                callers.append((rel, s, g, raii, hit["kinds"] if hit else []))
    p("TREE working: covered files %d; files that touch the clip %d" % (n_files, len(callers)))
    for rel, s, g, raii, kinds in sorted(callers):
        p("  sets=%d gets=%d raii=%s %s %s" % (s, g, raii, rel, ("HIT " + ",".join(kinds)) if kinds else "ok"))


def main():
    show, seed = show_args()
    if "--tree" in sys.argv:
        scan_tree()
        return
    files = glob.glob(os.path.join(D, "*.jsonl")) + glob.glob(os.path.join(D, "*", "subagents", "*.jsonl"))
    n_scan = 0
    cov = collections.Counter()
    clipcalls = collections.Counter()
    hits = collections.defaultdict(list)
    kinds = collections.defaultdict(collections.Counter)
    for f in files:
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
                if not k1.applies(rel):
                    continue
                name = "Write" if b["name"] == "Write" else "Edit"  # MultiEdit counts with Edit
                cov[name] += 1
                ps = pairs(b["name"], tin)
                if any(k1.counts(new)[0] > k1.counts(old)[0] for new, old in ps):
                    clipcalls[name] += 1
                hit = k1.classify(rel, ps)
                if hit:
                    hits[name].append((os.path.basename(f), hit, ps))
                    for k in hit["kinds"]:
                        kinds[name][k] += 1
    p("transcripts: %d; Write/Edit/MultiEdit calls: %d; on covered files: %s; adding a set_clip_area call: %s" % (
        len(files), n_scan, dict(cov), dict(clipcalls)))
    for name in ("Edit", "Write"):
        h = hits[name]
        tag = " (UPPER BOUND: old text unknown)" if name == "Write" else ""
        p("%s HITS: %d of %d covered calls (%d added a clip call)%s; kinds %s; distinct paths %d; distinct transcripts %d" % (
            name, len(h), cov[name], clipcalls[name], tag, dict(kinds[name]),
            len({x[1]["path"] for x in h}), len({x[0] for x in h})))
        rng = random.Random(seed)
        for fn, hit, ps in rng.sample(h, min(show, len(h))):
            p("  %s %s kinds=%s" % (fn[:8], hit["path"], hit["kinds"]))
            for new, old in ps:
                lines = [ln.strip()[:110] for ln in new.split("\n") if _CLIP_LINE.search(ln)]
                for ln in lines[:4]:
                    p("      + %s" % ln)


if __name__ == "__main__":
    main()
