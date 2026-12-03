"""Read-only replay of rule G1 over the project's transcripts, and a scan of today's tree.

Usage: python -X utf8 replay_g1.py [--show N] [--seed K] [--tree] [--root DIR]
Transcripts: runs the shipped classify() on every successful Write/Edit/MultiEdit tool_use on the
four covered files (tool_use ids de-duplicated; sidechains repeat them). A Write's original text comes
from the tool_result's originalFile (old = '' when absent: an UPPER BOUND). game.h edits are judged
without the file (the member is assumed to be inside class CGame: an upper bound for the server's
game.h, which also holds structs). misplaced_def uses TODAY's headers. Prints hits per tool, file and
kind, and a seeded sample with the added definition lines, for hand-checking. Also prints how many
calls only REMOVED definitions (the HH-0333 move-out direction) to show they stay silent.
--tree: definitions in the two game.cpp files and member declarations in the two game.h files today
(the catch-all's size), and the non-CGame definitions that are declared in another header (misplaced).
Writes nothing.
"""
import collections
import glob
import json
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from hooklib import decls, output, paths  # noqa: E402
from rules.write import g1_game_catchall as g1  # noqa: E402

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
    look = decls.declared_elsewhere(root)
    for rel in g1.CPP_FILES + g1.HDR_FILES:
        full = os.path.join(root, rel)
        text = open(full, encoding="utf-8", errors="replace").read()
        lines = text.count("\n") + 1
        if g1.kind_of(rel) == "cpp":
            defs = g1.definitions(text)
            mem = sum(n for q, n in defs.items() if q.startswith("CGame::"))
            other = {q: n for q, n in defs.items() if not q.startswith("CGame::")}
            mis = {q: look(q.split("::")[-1], rel) for q in other}
            mis = {q: h for q, h in mis.items() if h}
            p("TREE %s: %d lines, %d definitions (%d CGame members, %d free/namespace); misplaced (declared in another header): %d" % (
                rel, lines, sum(defs.values()), mem, sum(other.values()), len(mis)))
            for q, h in sorted(mis.items())[:12]:
                p("    misplaced %s -> %s" % (q, h))
        else:
            span = g1.class_span(text)
            cand = [(n, o) for n, o in g1.member_decls(text) if span and span[0] <= o < span[1]]
            p("TREE %s: %d lines, class CGame spans %s, %d member function declarations inside it" % (rel, lines, span, len(cand)))


def main():
    show, seed = arg("--show", 8), arg("--seed", 1)
    if "--tree" in sys.argv:
        scan_tree(arg("--root", ROOT))
        return
    look = decls.declared_elsewhere(ROOT)
    files = glob.glob(os.path.join(D, "*.jsonl")) + glob.glob(os.path.join(D, "*", "subagents", "*.jsonl"))
    seen = set()
    n_scan = 0
    cov = collections.Counter()
    removal_only = collections.Counter()
    write_orig = collections.Counter()
    hits = collections.defaultdict(list)
    by_file = collections.Counter()
    by_kind = collections.Counter()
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
                    if g1.applies(rel):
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
                        write_orig["known" if isinstance(orig, str) else "unknown (upper bound)"] += 1
                    ps = pairs(name, tin, orig if isinstance(orig, str) else "")
                    if g1.kind_of(rel) == "cpp" and any(sum(g1.definitions(old).values()) > sum(g1.definitions(new).values())
                                                        for new, old in ps):
                        removal_only[tool] += 1
                    hit = g1.classify(rel, ps, None, look)
                    if hit:
                        hits[tool].append((os.path.basename(f), hit, ps))
                        by_file[(tool, hit["path"])] += 1
                        for k in hit["kinds"]:
                            by_kind[(tool, k)] += 1
    p("transcripts: %d; Write/Edit/MultiEdit tool_use: %d; successful on the 4 covered files: %s" % (len(files), n_scan, dict(cov)))
    p("Write originals: %s; calls that net-REMOVED a definition from game.cpp: %s" % (dict(write_orig), dict(removal_only)))
    for tool in ("Edit", "Write"):
        h = hits[tool]
        tag = " (UPPER BOUND: old text unknown for most)" if tool == "Write" else ""
        p("%s HITS: %d of %d covered calls%s; per kind %s; per file %s; distinct transcripts %d" % (
            tool, len(h), cov[tool], tag, {k: v for (t, k), v in by_kind.items() if t == tool},
            {k: v for (t, k), v in by_file.items() if t == tool}, len({x[0] for x in h})))
    for tool in ("Edit", "Write"):
        h = hits[tool]
        p("== sample %s hits (%d)" % (tool, len(h)))
        rng = random.Random(seed)
        for fn, hit, ps in rng.sample(h, min(show, len(h))):
            p("  %s %s kinds=%s names=%s hdr=%s" % (fn[:8], hit["path"], hit["kinds"], hit["names"][:4], hit["headers"]))
            simple = hit["names"][0].split("::")[-1] if hit["names"] else ""
            for new, old in ps:
                sig = [x.strip()[:110] for x in new.split("\n") if simple and simple + "(" in x and simple + "(" not in old]
                if sig:
                    p("      + %s" % sig[0])
                    break


if __name__ == "__main__":
    main()
