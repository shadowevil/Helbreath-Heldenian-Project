"""Hand-check helper: prints the matched ticket-CLI snippet for a seeded random sample of fired commands.
Usage: python -X utf8 sample_p1.py [N] [seed] [kind]"""
import os
import random
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import replay_p1 as r  # noqa: E402
from rules.execute import p1_bot_support as p1  # noqa: E402

N = int(sys.argv[1]) if len(sys.argv) > 1 else 40
seed = int(sys.argv[2]) if len(sys.argv) > 2 else 1206
want = sys.argv[3] if len(sys.argv) > 3 else None
SNIP = re.compile(r"(?:tickets|author)\.py\s+(?:--json\s+)?(?:set|new)\b[^;&|\n]{0,140}", re.I)
rows = {}
for f, sub, tool, cmd, ts in r.calls():
    if not p1.PREFILTER.search(cmd):
        continue
    fs = p1.classify(cmd, tool == "PowerShell", cwd=r.ROOT, root=r.ROOT, read_file=r.read_file)
    for x in fs:
        if want and x["kind"] != want:
            continue
        snips = [m.group(0) for m in SNIP.finditer(re.sub(r"\s+", " ", cmd))]
        rows[(x["kind"], x["ticket"], x["summary"], ts[:10])] = (x, snips[:2], "sub" if sub else "main")
keys = sorted(rows)
random.Random(seed).shuffle(keys)
print("distinct (kind,ticket,summary,day): %d" % len(keys))
for k in keys[:N]:
    x, snips, who = rows[k]
    print("%s %s %s %s tags=%s | %s | %s" % (k[3], who, x["kind"], x["ticket"], ",".join(x["tags"]), x["summary"][:60],
                                          " ## ".join(s[:150] for s in snips).encode("ascii", "replace").decode()))
