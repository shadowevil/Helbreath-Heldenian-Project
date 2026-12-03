"""Read-only: list every covered Write/Edit that adds a set_clip_area call, with its counts and verdict.
Usage: python -X utf8 replay_k1_near.py   (the hand-check list when K1 has zero or few hits)"""
import glob
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from hooklib import output, paths  # noqa: E402
from rules.write import k1_clip_balance as k1  # noqa: E402
import replay_k1 as r  # noqa: E402

for f in glob.glob(os.path.join(r.D, "*.jsonl")) + glob.glob(os.path.join(r.D, "*", "subagents", "*.jsonl")):
    for ln in open(f, encoding="utf-8", errors="replace"):
        if "set_clip_area" not in ln or '"tool_use"' not in ln:
            continue
        try:
            o = json.loads(ln)
        except ValueError:
            continue
        for b in ((o.get("message") or {}).get("content") or []):
            if isinstance(b, dict) and b.get("type") == "tool_use" and b.get("name") in ("Write", "Edit", "MultiEdit"):
                tin = b.get("input") or {}
                rel = paths.rel_to_root(tin.get("file_path") or "", r.ROOT)
                if not k1.applies(rel):
                    continue
                ps = r.pairs(b["name"], tin)
                if any(k1.counts(n)[0] > k1.counts(old)[0] for n, old in ps):
                    print(output.ascii_text("%s %s %s counts_new=%s verdict=%s" % (
                        os.path.basename(f)[:8], b["name"], rel, [k1.counts(n)[:2] for n, _ in ps], k1.classify(rel, ps))))
