"""Read-only replay of rule O1 over the project's transcripts, and a scan of today's tree.

Usage: python -X utf8 replay_o1.py [--show N] [--seed K] [--tree] [--root DIR]
Transcripts: runs the shipped classify() on every Write/Edit/MultiEdit tool_use on a covered file that
did not fail. A Write's original text comes from the matching tool_result (toolUseResult.originalFile,
joined by tool_use_id); when absent the Write is classified with old = '' (an upper bound). Reports
hits per tool and kind, the top tokens, and a seeded sample per kind (--show per kind) for hand-checking.
--tree: tokens per kind and per file over the covered files of the working tree (the backlog).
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
from rules.write import o1_os_calls as o1  # noqa: E402

D = r"C:\Users\ShadowEvil\.claude\projects\C--Users-ShadowEvil-source-Helbreath-Heldenian-Project"
ROOT = "C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project"
KINDS = ("include", "winapi", "wintype", "msvc", "posix", "ifdef", "win_only")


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
    kinds = collections.Counter()
    toks = collections.Counter()
    per_file = collections.defaultdict(collections.Counter)
    n_files = n_plat = 0
    for dp, dn, fns in os.walk(os.path.join(root, "sources")):
        for f in fns:
            full = os.path.join(dp, f)
            rel = paths.rel_to_root(full, root)
            if not o1.applies(rel):
                continue
            fn = o1.parity_tokens if o1.is_platform_file(rel) else o1.tokens
            n_plat += o1.is_platform_file(rel)
            n_files += 1
            for k, t in fn(open(full, encoding="utf-8", errors="replace").read()):
                kinds[k] += 1
                toks[(k, t)] += 1
                per_file[rel][k] += 1
    p("TREE %s: covered files %d (platform files %d)" % (root, n_files, n_plat))
    p("  tokens by kind: %s (total %d); files with a token: %d" % (dict(kinds), sum(kinds.values()), len(per_file)))
    for rel, c in sorted(per_file.items(), key=lambda kv: -sum(kv[1].values()))[:15]:
        p("    %5d %s %s" % (sum(c.values()), rel, dict(c)))
    p("  top tokens: %s" % toks.most_common(30))


def main():
    show, seed = arg("--show", 6), arg("--seed", 1)
    if "--tree" in sys.argv:
        scan_tree(arg("--root", ROOT))
        return
    files = glob.glob(os.path.join(D, "*.jsonl")) + glob.glob(os.path.join(D, "*", "subagents", "*.jsonl"))
    n_scan = 0
    cov = collections.Counter()
    write_orig = collections.Counter()
    hits = collections.defaultdict(list)
    by_kind = collections.defaultdict(collections.Counter)
    toks = collections.Counter()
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
                    if o1.applies(rel):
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
                    hit = o1.classify(rel, ps)
                    if hit:
                        hits[tool].append((os.path.basename(f), hit, ps))
                        for k in hit["kinds"]:
                            by_kind[tool][k] += 1
                        for s in hit["samples"]:
                            toks[s] += 1
    p("transcripts: %d; Write/Edit/MultiEdit tool_use: %d; successful on covered files: %s" % (len(files), n_scan, dict(cov)))
    p("Write originals: %s" % dict(write_orig))
    for tool in ("Edit", "Write"):
        h = hits[tool]
        tag = " (Writes without original are an UPPER BOUND)" if tool == "Write" else ""
        p("%s HITS: %d of %d covered calls%s; per kind (calls) %s; distinct paths %d; distinct transcripts %d" % (
            tool, len(h), cov[tool], tag, dict(by_kind[tool]), len({x[1]["path"] for x in h}), len({x[0] for x in h})))
    p("top tokens: %s" % toks.most_common(15))
    for k in KINDS:
        pool = [x for x in hits["Edit"] if k in x[1]["kinds"]] or [x for x in hits["Write"] if k in x[1]["kinds"]]
        p("== sample kind %s (%d Edit-or-Write hit calls in pool)" % (k, len(pool)))
        rng = random.Random(seed)
        for fn, hit, ps in rng.sample(pool, min(show, len(pool))):
            p("  %s %s %s" % (fn[:8], hit["path"], hit["samples"]))


if __name__ == "__main__":
    main()
