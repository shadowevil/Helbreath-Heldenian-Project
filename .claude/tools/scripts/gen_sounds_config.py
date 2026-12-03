"""Generate staged/client/data/general/config/sounds.json, the client's sound display-id table (HH-0609).

Each sound the client plays is addressed by kind and number (the slots of the old sounds/<kind>/<c|m|e><N>.wav
files). The table maps them to the named files in general/sounds/; the client appends ".wav". It is built from
the trial's provenance (working/archive/data_trial/_dev/sounds_from.json, named -> old slot). Where several
names came from one slot (identical files), the first name in sorted order is used. Slots archived as unused
have no entry. Every name is checked to exist. Usage: python gen_sounds_config.py [--dry-run]
"""
import json
import os
import sys

R = r"C:\Users\ShadowEvil\source\Helbreath-Heldenian-Project"
FROM = R + r"\working\archive\data_trial\_dev\sounds_from.json"
SOUNDS = R + r"\staged\client\data\general\sounds"
OUT = R + r"\staged\client\data\general\config\sounds.json"
KINDS = {"character": ("character", "c"), "monster": ("monster", "m"), "effect": ("effects", "e")}

src = json.load(open(FROM, encoding="utf-8"))["sounds"]
table = {kind: {} for kind in KINDS}
for name in sorted(src):
	folder, num = src[name].split("/")
	kind = next(k for k, (f, p) in KINDS.items() if f == folder)
	n = int(num[len(KINDS[kind][1]):])
	assert os.path.isfile(os.path.join(SOUNDS, *name.split("/")) + ".wav"), name
	table[kind].setdefault(n, name)
doc = {kind: {str(n): table[kind][n] for n in sorted(table[kind])} for kind in KINDS}
lines = ["{"]
for i, kind in enumerate(KINDS):
	lines.append('\t"%s": {' % kind)
	items = list(doc[kind].items())
	for j, (n, name) in enumerate(items):
		lines.append('\t\t"%s": "%s"%s' % (n, name, "," if j < len(items) - 1 else ""))
	lines.append("\t}" + ("," if i < len(KINDS) - 1 else ""))
lines.append("}")
text = "\n".join(lines) + "\n"
assert json.loads(text) == doc
print(", ".join("%s %d" % (k, len(v)) for k, v in doc.items()))
if "--dry-run" not in sys.argv:
	open(OUT, "w", encoding="utf-8", newline="\n").write(text)
	print("wrote " + OUT)
