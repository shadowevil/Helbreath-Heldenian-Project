"""Read-only replay of rule U1 over the project's transcripts, and a scan of today's tree.

Usage: python -X utf8 replay_u1.py [--show N] [--seed K] [--tree] [--root DIR]
Transcripts: runs the shipped classify() on every Write/Edit/MultiEdit tool_use on a covered file
that did not fail. A Write's original text comes from the matching tool_result (toolUseResult.
originalFile, joined by tool_use_id); when absent the Write is classified with old = '' (an upper
bound). Reports hits per tool and kind, and a seeded sample per kind (--show per kind) with the
matching lines, for hand-checking.
--tree: scan() sites per kind over the covered files of the working tree (the B9 backlog).
"""
import collections
import glob
import json
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from hooklib import output, paths  # noqa: E402
from rules.write import u1_bot_tunable as u1  # noqa: E402

D = r"C:\Users\ShadowEvil\.claude\projects\C--Users-ShadowEvil-source-Helbreath-Heldenian-Project"
ROOT = "C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project"


def arg(flag, default):
    a = sys.argv
    return type(default)(a[a.index(flag) + 1]) if flag in a else default


def p(s):
    print(output.ascii_text(s))


def pairs(name, tin, orig):
    if name == "Write":
        return [(tin.get("content") or "", orig or "")]
    edits = tin.get("edits") if name == "MultiEdit" else [tin]
    return [(e.get("new_string") or "", e.get("old_string") or "") for e in edits or [] if isinstance(e, dict)]


def scan_tree(root):
    tot = collections.Counter()
    per_file = collections.defaultdict(collections.Counter)
    n_files = 0
    base = os.path.join(root, "sources", "bot_host")
    for f in sorted(os.listdir(base)):
        full = os.path.join(base, f)
        rel = paths.rel_to_root(full, root)
        if not u1.applies(rel):
            continue
        n_files += 1
        text = open(full, encoding="utf-8", errors="replace").read()
        for k, v in u1.scan(text).items():
            if v:
                tot[k] += len(v)
                per_file[rel][k] += len(v)
    p("TREE %s: covered files %d" % (root, n_files))
    p("  sites by kind: %s (total %d)" % (dict(tot), sum(tot.values())))
    for rel, c in sorted(per_file.items(), key=lambda kv: -sum(kv[1].values()))[:12]:
        p("    %5d %s %s" % (sum(c.values()), rel, dict(c)))


def lines_for(kind, new):
    """Source lines of `new` that carry a site of `kind` (for the hand check)."""
    out = []
    for line in new.split("\n"):
        if u1.scan(line)[kind]:
            out.append(line.strip()[:130])
    return out


def main():
    show, seed = arg("--show", 6), arg("--seed", 1)
    if "--tree" in sys.argv:
        scan_tree(arg("--root", ROOT))
        return
    files = glob.glob(os.path.join(D, "*.jsonl")) + glob.glob(os.path.join(D, "*", "subagents", "*.jsonl"))
    n_scan = 0
    cov = collections.Counter()
    adding = collections.Counter()
    write_orig = collections.Counter()
    hits = collections.defaultdict(list)
    by_kind = collections.defaultdict(collections.Counter)
    seen = set()
    for f in files:
        pending = {}
        for ln in open(f, encoding="utf-8", errors="replace"):
            if '"tool_use"' not in ln and '"tool_result"' not in ln:
                continue
            try:
                o = json.loads(ln)
            except ValueError:
                continue
            cont = (o.get("message") or {}).get("content")
            if not isinstance(cont, list):
                continue
            for b in cont:
                if not isinstance(b, dict):
                    continue
                if b.get("type") == "tool_use" and b.get("name") in ("Write", "Edit", "MultiEdit"):
                    if b.get("id") in seen:
                        continue
                    seen.add(b.get("id"))
                    tin = b.get("input") or {}
                    rel = paths.rel_to_root(tin.get("file_path") or "", ROOT)
                    n_scan += 1
                    if u1.applies(rel):
                        pending[b.get("id")] = (b["name"], tin, rel)
                elif b.get("type") == "tool_result" and b.get("tool_use_id") in pending:
                    name, tin, rel = pending.pop(b["tool_use_id"])
                    if b.get("is_error"):
                        continue
                    tur = o.get("toolUseResult")
                    orig = tur.get("originalFile") if isinstance(tur, dict) else None
                    tool = "Write" if name == "Write" else "Edit"
                    cov[tool] += 1
                    if tool == "Write":
                        kind = ("known" if isinstance(orig, str) else
                                "create (old text is genuinely empty)" if isinstance(tur, dict) and tur.get("type") == "create"
                                else "unknown (upper bound)")
                        write_orig[kind] += 1
                    ps = pairs(name, tin, orig if isinstance(orig, str) else "")
                    if any(sum(u1.counts(new).values()) > sum(u1.counts(old).values()) for new, old in ps):
                        adding[tool] += 1
                    hit = u1.classify(rel, ps)
                    if hit:
                        hits[tool].append((os.path.basename(f), hit, ps))
                        for k in hit["counts"]:
                            by_kind[tool][k] += 1
    p("transcripts: %d; Write/Edit/MultiEdit tool_use: %d; successful on covered files: %s; adding a site: %s" % (
        len(files), n_scan, dict(cov), dict(adding)))
    p("Write originals: %s" % dict(write_orig))
    for tool in ("Edit", "Write"):
        h = hits[tool]
        tag = " (Writes without original are an UPPER BOUND)" if tool == "Write" else ""
        p("%s HITS: %d of %d covered calls%s; per kind (calls) %s; distinct paths %d; distinct transcripts %d" % (
            tool, len(h), cov[tool], tag, dict(by_kind[tool]), len({x[1]["path"] for x in h}), len({x[0] for x in h})))
    for k in u1.KINDS:
        pool = [x for x in hits["Edit"] if k in x[1]["kinds"]] or [x for x in hits["Write"] if k in x[1]["kinds"]]
        p("== sample kind %s (%d Edit-or-Write hit calls in pool)" % (k, len(pool)))
        rng = random.Random(seed)
        for fn, hit, ps in rng.sample(pool, min(show, len(pool))):
            p("  %s %s" % (fn[:8], hit["path"]))
            c = 0
            for new, old in ps:
                for line in lines_for(k, new):
                    if c < 2:
                        p("      + %s" % line)
                        c += 1


if __name__ == "__main__":
    main()
