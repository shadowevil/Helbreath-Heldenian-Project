"""Read-only replay of rule T1 over the project's transcripts, and a scan of today's tree.

Usage: python -X utf8 replay_t1.py [--show N] [--seed K] [--tree] [--root DIR]
Transcripts: runs the shipped classify() on every Write/Edit/MultiEdit tool_use on a covered file
that did not fail. A Write's original text comes from the matching tool_result (toolUseResult.
originalFile, joined by tool_use_id); when it is absent the Write is classified with old = '' and
counted as an upper bound. Reports hits per tool and per kind, the snprintf and mem_zero names, and
a seeded sample per kind (--show per kind) with the matching lines, for hand-checking.
--tree: counts() per kind over the covered files of the working tree (the migration backlog), with
the top files. Writes nothing.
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
from rules.write import t1_modern_strings as t1  # noqa: E402

D = r"C:\Users\ShadowEvil\.claude\projects\C--Users-ShadowEvil-source-Helbreath-Heldenian-Project"
ROOT = "C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project"
_LINE = {
    "c_call": re.compile(r"str(?:cpy|ncpy|cat|ncat|tok|len|cmp|ncmp|chr|rchr|str|dup|casecmp|icmp|nicmp)|printf|hb_str"),
    "char_array": re.compile(r"\bchar\s+\w+\s*\[|array<\s*char"),
    "char_ptr": re.compile(r"\bchar\s*\*|char\s+const\s*\*"),
    "holder": re.compile(r"[mgs]_(?:msg|message|temp|tmp|scratch|buf|buffer|\w+_buf)"),
    "mem_zero": re.compile(r"memset|ZeroMemory|bzero"),
}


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
    names = collections.Counter()
    per_file = collections.defaultdict(collections.Counter)
    n_files = 0
    for dp, dn, fn in os.walk(os.path.join(root, "sources")):
        for f in fn:
            full = os.path.join(dp, f)
            rel = paths.rel_to_root(full, root)
            if not t1.applies(rel):
                continue
            n_files += 1
            try:
                text = open(full, encoding="utf-8", errors="replace").read()
            except OSError:
                continue
            found = t1.scan(text, t1._is_wire_file(rel))
            for k, v in found.items():
                if not v:
                    continue
                tot[k] += len(v)
                per_file[rel][k] += len(v)
                if k in ("c_call", "mem_zero"):
                    names.update(v)
    p("TREE %s: covered files %d" % (root, n_files))
    p("  sites by kind (added-text rules would count each as one): %s" % dict(tot))
    p("  c_call/mem_zero names: %s" % dict(names.most_common(20)))
    p("  files with any site: %d" % len(per_file))
    for rel, c in sorted(per_file.items(), key=lambda kv: -sum(kv[1].values()))[:12]:
        p("    %5d %s %s" % (sum(c.values()), rel, dict(c)))


def main():
    show, seed = arg("--show", 5), arg("--seed", 1)
    if "--tree" in sys.argv:
        scan_tree(arg("--root", ROOT))
        return
    files = glob.glob(os.path.join(D, "*.jsonl")) + glob.glob(os.path.join(D, "*", "subagents", "*.jsonl"))
    n_scan = 0
    cov = collections.Counter()
    adding = collections.Counter()
    write_orig = collections.Counter()
    hits = collections.defaultdict(list)       # tool -> [(file, hit, pairs)]
    by_kind = collections.defaultdict(collections.Counter)
    names = collections.defaultdict(collections.Counter)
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
                    if t1.applies(rel):
                        pending[b.get("id")] = (b["name"], tin, rel)
                elif b.get("type") == "tool_result" and b.get("tool_use_id") in pending:
                    name, tin, rel = pending.pop(b["tool_use_id"])
                    if b.get("is_error"):
                        continue
                    tur = o.get("toolUseResult")
                    orig = tur.get("originalFile") if isinstance(tur, dict) else None
                    tool = "Write" if name == "Write" else "Edit"  # MultiEdit counts with Edit
                    cov[tool] += 1
                    if tool == "Write":
                        kind = ("known" if isinstance(orig, str) else
                                "create (old text is genuinely empty)" if isinstance(tur, dict) and tur.get("type") == "create"
                                else "unknown (upper bound)")
                        write_orig[kind] += 1
                    ps = pairs(name, tin, orig if isinstance(orig, str) else "")
                    if any(sum(t1.counts(new).values()) > sum(t1.counts(old).values()) for new, old in ps):
                        adding[tool] += 1
                    hit = t1.classify(rel, ps)
                    if hit:
                        hits[tool].append((os.path.basename(f), hit, ps))
                        for k, n in hit["counts"].items():
                            by_kind[tool][k] += 1
                        for new, old in ps:
                            sc = t1.scan(new, t1._is_wire_file(rel))
                            for k in ("c_call", "mem_zero"):
                                names[tool].update(sc[k])
    p("transcripts: %d; Write/Edit/MultiEdit tool_use: %d; successful on covered files: %s; adding a site: %s" % (
        len(files), n_scan, dict(cov), dict(adding)))
    p("Write originals: %s" % dict(write_orig))
    for tool in ("Edit", "Write"):
        h = hits[tool]
        tag = " (Writes without original are an UPPER BOUND)" if tool == "Write" else ""
        p("%s HITS: %d of %d covered calls%s; per kind (calls) %s; distinct paths %d; distinct transcripts %d" % (
            tool, len(h), cov[tool], tag, dict(by_kind[tool]), len({x[1]["path"] for x in h}), len({x[0] for x in h})))
        p("  names (all added sites in hit calls) c_call/mem_zero: %s" % dict(names[tool].most_common(14)))
    p("snprintf: Edit hit calls naming it: %d; mem_zero Edit hit calls: %d (Write: %d / %d)" % (
        sum(1 for x in hits["Edit"] if "snprintf" in x[1]["names"]), by_kind["Edit"]["mem_zero"],
        sum(1 for x in hits["Write"] if "snprintf" in x[1]["names"]), by_kind["Write"]["mem_zero"]))
    for k in t1.KINDS:
        pool = [x for x in hits["Edit"] if k in x[1]["kinds"]] or [x for x in hits["Write"] if k in x[1]["kinds"]]
        p("== sample kind %s (%d Edit-or-Write hit calls in pool)" % (k, len(pool)))
        rng = random.Random(seed)
        for fn, hit, ps in rng.sample(pool, min(show, len(pool))):
            p("  %s %s kinds=%s" % (fn[:8], hit["path"], hit["kinds"]))
            c = 0
            for new, old in ps:
                for line in new.split("\n"):
                    if _LINE[k].search(line) and c < 3:
                        p("      + %s" % line.strip()[:120])
                        c += 1


if __name__ == "__main__":
    main()
