"""Read-only replay of rule C1 over the project's transcripts, and a scan of today's tree.

Usage: python -X utf8 replay_c1.py [--show N] [--tree | --head] [--tree-sample] [--seed K]
Transcripts: runs the shipped classify() on every Write/Edit/MultiEdit tool_use on a covered file.
A Write's original text is not in the tool_use (only in its result), so a Write is classified with
old = '' (an upper bound: a rewrite that kept an old banner counts). Writes and edits are reported
separately; --show prints a seeded random sample of hits per tool for hand-checking.
--tree: findings() over every covered file in the working tree with an empty baseline (the backlog), by
kind; --head does the same on the committed HEAD blobs (read-only git); --tree-sample prints a random
sample per kind for hand-checking.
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
from hooklib import output, paths  # noqa: E402
from rules.write import c1_comment_style as c1  # noqa: E402

D = r"C:\Users\ShadowEvil\.claude\projects\C--Users-ShadowEvil-source-Helbreath-Heldenian-Project"
ROOT = "C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project"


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


def tree_texts(head):
    """(rel, text) for every covered file: the working tree, or the committed HEAD blobs (read-only git)."""
    if head:
        import subprocess
        names = subprocess.run(["git", "-C", ROOT, "ls-tree", "-r", "--name-only", "HEAD", "sources"],
                               capture_output=True, text=True, encoding="utf-8").stdout.split("\n")
        for rel in names:
            if c1.applies(rel):
                blob = subprocess.run(["git", "-C", ROOT, "show", "HEAD:" + rel], capture_output=True).stdout
                yield rel, blob.decode("utf-8", "replace")
        return
    for dp, dn, fn in os.walk(os.path.join(ROOT, "sources")):
        for f in fn:
            full = os.path.join(dp, f)
            rel = paths.rel_to_root(full, ROOT)
            if c1.applies(rel):
                try:
                    yield rel, open(full, encoding="utf-8", errors="replace").read()
                except OSError:
                    continue


def scan_tree(head):
    by_kind = collections.Counter()
    by_file = collections.Counter()
    n_files = 0
    for rel, text in tree_texts(head):
        n_files += 1
        found = c1.findings(text)
        for (k, _), n in found.items():
            by_kind[k] += n
        if found:
            by_file[rel] += sum(found.values())
    p("TREE %s (empty baseline): covered files %d; files with findings %d; findings by kind %s" % (
        "HEAD" if head else "working", n_files, len(by_file), dict(by_kind)))
    for rel, n in by_file.most_common(5):
        p("  %5d %s" % (n, rel))
    if "--tree-sample" in sys.argv:
        rng = random.Random(show_args()[1])
        allf = [(rel, k, t) for rel, text in tree_texts(head) for (k, t) in c1.findings(text)]
        for kind in ("tombstone", "author_tag", "date_tag", "star_banner"):
            sub = [x for x in allf if x[1] == kind]
            p("  sample %s (%d distinct):" % (kind, len(sub)))
            for rel, k, t in rng.sample(sub, min(show_args()[0], len(sub))):
                p("    %s | %s" % (rel, t[:110]))


def main():
    show, seed = show_args()
    if "--tree" in sys.argv or "--head" in sys.argv:
        scan_tree("--head" in sys.argv)
        return
    files = glob.glob(os.path.join(D, "*.jsonl")) + glob.glob(os.path.join(D, "*", "subagents", "*.jsonl"))
    n_scan = 0
    cov = collections.Counter()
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
                if not c1.applies(rel):
                    continue
                name = "Write" if b["name"] == "Write" else "Edit"  # MultiEdit counts with Edit
                cov[name] += 1
                ps = pairs(b["name"], tin)
                hit = c1.classify(rel, ps)
                if hit:
                    # the matched fragments, for hand-checking
                    added = collections.Counter()
                    for new, old in ps:
                        added.update(c1.findings(new) - c1.findings(old))
                    hits[name].append((os.path.basename(f), hit, sorted(added)))
                    for k in hit["kinds"]:
                        kinds[name][k] += 1
    p("transcripts: %d; Write/Edit/MultiEdit calls: %d; on covered files: %s" % (len(files), n_scan, dict(cov)))
    for name in ("Edit", "Write"):
        h = hits[name]
        tag = " (UPPER BOUND: old text unknown)" if name == "Write" else ""
        p("%s HITS: %d of %d covered calls%s; kinds %s; distinct paths %d; distinct transcripts %d" % (
            name, len(h), cov[name], tag, dict(kinds[name]), len({x[1]["path"] for x in h}),
            len({x[0] for x in h})))
        rng = random.Random(seed)
        for fn, hit, added in rng.sample(h, min(show, len(h))):
            p("  %s %s kinds=%s" % (fn[:8], hit["path"], hit["kinds"]))
            for k, t in added[:3]:
                p("      %s: %s" % (k, t[:100]))


if __name__ == "__main__":
    main()
