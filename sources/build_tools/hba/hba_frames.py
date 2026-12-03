"""Frame tables of the asset tree, for spritesheet entries (HH-0609).

A picture's frames are in the file beside it: <name>.frames.json next to <name>.png (user, 2026-12-01):

	{"format": 1, "fields": ["x", "y", "w", "h", "pivot_x", "pivot_y"],
	 "frames": [[x, y, w, h, pivot_x, pivot_y], ...]}

It holds positions only. Names of sets, objects and frames are config and live in general/config/ (user, 2026-12-01:
"All config jsons should live in general/config/"), as [first, count] or a frame index into the table. When the tree is
packed, the picture becomes a spritesheet entry carrying the table (the HBA1 frame record) and the .frames.json is not
stored. A .frames.json without its picture, a frame outside its picture, a value that does not fit the record, a key
other than these, or a layout other than dumps writes is an error, so unpack gives every file back byte for byte.
"""

import json
import os
import struct

from PIL import Image

META = struct.Struct("<4HI")
FRAME = struct.Struct("<4H2h")
SUFFIX = ".frames.json"
FIELDS = ["x", "y", "w", "h", "pivot_x", "pivot_y"]


class frames_error(Exception):
	pass


def _check(rel, doc, w, h):
	if not isinstance(doc, dict) or doc.get("format") != 1 or doc.get("fields", FIELDS) != FIELDS or not isinstance(doc.get("frames"), list):
		raise frames_error("%s: not a format 1 frames file" % rel)
	unknown = set(doc) - {"format", "fields", "logical_size", "frames"}
	if unknown:
		raise frames_error("%s: unknown keys %s (names belong in general/config)" % (rel, sorted(unknown)))
	logical = doc.get("logical_size", [w, h])
	if not (isinstance(logical, list) and len(logical) == 2 and all(type(x) is int and 0 < x <= 0xFFFF for x in logical)):
		raise frames_error("%s: logical_size %r is not two sizes from 1 to 65535" % (rel, logical))
	table = []
	for f in doc["frames"]:
		if not (isinstance(f, list) and len(f) == 6 and all(type(x) is int for x in f)):
			raise frames_error("%s: frame %r is not six whole numbers" % (rel, f))
		x, y, fw, fh, px, py = f
		if min(x, y, fw, fh) < 0 or x + fw > w or y + fh > h:
			raise frames_error("%s: frame %r is outside the %dx%d picture" % (rel, f, w, h))
		if not (-0x8000 <= px < 0x8000 and -0x8000 <= py < 0x8000):
			raise frames_error("%s: pivot of %r does not fit the record" % (rel, f))
		table.append(tuple(f))
	if len(table) > 0xFFFFFFFF:
		raise frames_error("%s: too many frames" % rel)
	return table, tuple(logical)


def loads(rel, blob):
	"""A frames file's JSON; a key given twice is an error."""
	def pairs(items):
		keys = [k for k, _ in items]
		if len(keys) != len(set(keys)):
			raise frames_error("%s: a key is given twice" % rel)
		return dict(items)
	try:
		return json.loads(blob.decode("utf-8"), object_pairs_hook=pairs)
	except (UnicodeDecodeError, json.JSONDecodeError) as err:
		raise frames_error("%s: %s" % (rel, err))


def build(tree):
	"""{picture rel: ([frame tuples], (logical w, logical h))} of every .frames.json in the tree."""
	tables = {}
	for base, dirs, names in os.walk(tree):
		dirs.sort()
		for n in sorted(names):
			if not n.endswith(SUFFIX):
				continue
			rel = os.path.relpath(os.path.join(base, n), tree).replace(os.sep, "/")
			pic = rel[:-len(SUFFIX)] + ".png"
			path = os.path.join(tree, pic)
			if os.path.basename(pic) not in names:  # exact case, so the packer finds its table
				raise frames_error("%s: %s is not in the tree (names are case-sensitive)" % (rel, pic))
			if not os.path.isfile(path):
				raise frames_error("%s: %s is not in the tree" % (rel, pic))
			with open(os.path.join(base, n), "rb") as f:
				blob = f.read()
			doc = loads(rel, blob)
			with Image.open(path) as im:
				w, h = im.size
			table, logical = tables[pic] = _check(rel, doc, w, h)
			if dumps(doc_of(w, h, table, logical)) != blob:
				raise frames_error("%s: not in the layout hba_frames.dumps writes, so unpack would not give it back" % rel)
	return tables


def doc_of(w, h, table, logical):
	"""The frames file of a w x h picture; logical_size only when it is not the picture's size."""
	doc = {"format": 1, "frames": [list(f) for f in table]}
	if tuple(logical) != (w, h):
		doc["logical_size"] = list(logical)
	return doc


def dumps(doc):
	"""A frames file as the tree keeps it: a frame per line."""
	lines = ['{', '\t"format": 1,', '\t"fields": %s,' % json.dumps(FIELDS)]
	if "logical_size" in doc:
		lines.append('\t"logical_size": %s,' % json.dumps(list(doc["logical_size"])))
	lines.append('\t"frames": [')
	lines.append(",\n".join("\t\t" + json.dumps(list(f)) for f in doc["frames"]))
	lines += ['\t]', '}']
	return ("\n".join(lines) + "\n").encode("utf-8")


def meta(w, h, frames, logical=None):
	"""The spritesheet entry's meta: sheet and logical size (the size it is drawn at), frame count, frame records."""
	lw, lh = logical or (w, h)
	return META.pack(w, h, lw, lh, len(frames)) + b"".join(FRAME.pack(*f) for f in frames)


def unmeta(blob):
	"""(w, h, [frame tuples], (logical w, logical h)) of a spritesheet entry's meta."""
	w, h, lw, lh, n = META.unpack_from(blob)
	if len(blob) != META.size + n * FRAME.size:
		raise frames_error("spritesheet meta of %d bytes for %d frames" % (len(blob), n))
	return w, h, [FRAME.unpack_from(blob, META.size + i * FRAME.size) for i in range(n)], (lw, lh)
