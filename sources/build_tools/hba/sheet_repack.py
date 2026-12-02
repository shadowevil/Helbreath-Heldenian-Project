"""Repack the asset tree's sheets compact, with a 2 px gap between frames (user, 2026-12-01: "all sheets should have a
2px gap and be compact").

Usage:
	python sheet_repack.py <tree> --dry-run     report each sheet's size before and after, write nothing
	python sheet_repack.py <tree>               repack, then check every frame pixel for pixel
	python sheet_repack.py <tree> --verify      only check that every sheet is packed (gap, no overlap, compact)

Each <name>.png with <name>.frames.json: the distinct frame rectangles are cut out and placed again row by row, tallest
first, 2 px apart and nothing at the edges, at the sheet width (out of a set of candidates) that comes closest to square,
then smallest. Frames that named the same rectangle still share one; empty frames sit at 0, 0. Pivots and frame order do
not change. A single frame smaller than its picture is cropped to it. Left as they are: a sheet drawn at a logical size
other than its picture's (a new size would change its scale; reported), world/tiles (a 34 px pitch, each 32 px tile with its 1 px
edge repeated around it so it does not seam when scaled) and world/rooms (a room's frames are the cells of one picture).
Exit 0 when all is well, 1 on a difference.
"""

import argparse
import os
import sys

from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hba_frames

GAP = 2
KEEP = ("world/tiles/", "world/rooms/")


def sheets(tree):
	for base, dirs, names in os.walk(tree):
		dirs.sort()
		for n in sorted(names):
			if n.endswith(hba_frames.SUFFIX):
				rel = os.path.relpath(os.path.join(base, n), tree).replace(os.sep, "/")
				yield rel[:-len(hba_frames.SUFFIX)] + ".png", rel


def layout(sizes, width):
	"""Shelf placement of (w, h) sizes, tallest first, at a width; ({index: (x, y)}, used w, used h)."""
	order = sorted(range(len(sizes)), key=lambda i: (-sizes[i][1], -sizes[i][0], i))
	pos, x, y, shelf, used_w = {}, 0, 0, 0, 0
	for i in order:
		w, h = sizes[i]
		if x and x + w > width:
			x, y, shelf = 0, y + shelf + GAP, 0
		pos[i] = (x, y)
		used_w = max(used_w, x + w)
		x += w + GAP
		shelf = max(shelf, h)
	return pos, used_w, y + shelf


def best_layout(sizes):
	widest = max(w for w, _ in sizes)
	total = sum(w for w, _ in sizes) + GAP * (len(sizes) - 1)
	area = sum(w * h for w, h in sizes)
	candidates = {widest, total} | {max(widest, int((area ** 0.5) * f)) for f in (0.6, 0.8, 1.0, 1.2, 1.5, 2.0, 3.0)}
	candidates |= {max(widest, total * k // 16) for k in range(1, 16)}
	candidates |= {max(widest, int((area ** 0.5) * (1 + k / 20))) for k in range(20)}
	best = None
	for width in sorted(candidates):
		pos, w, h = layout(sizes, width)
		# closest to square first (a long strip is no use as a texture), then the smallest area
		if w <= 0xFFFF and h <= 0xFFFF and (best is None or (max(w, h), w * h) < (max(best[1], best[2]), best[1] * best[2])):
			best = (pos, w, h)
	if best is None:
		raise hba_frames.frames_error("no layout fits in 65535 x 65535")
	return best


def repack_one(tree, pic, side, write):
	with open(os.path.join(tree, side), "rb") as f:
		doc = hba_frames.loads(side, f.read())
	im = Image.open(os.path.join(tree, pic)).convert("RGBA")
	table, logical = hba_frames._check(side, doc, *im.size)
	rects = [r for r in dict.fromkeys((x, y, w, h) for x, y, w, h, _, _ in table) if r[2] and r[3]]
	if not rects:
		return im.size, im.size
	pos, w, h = best_layout([(rw, rh) for _, _, rw, rh in rects])
	if (w, h) == im.size and all(pos[i] == r[:2] for i, r in enumerate(rects)):
		return im.size, im.size
	if tuple(logical) != im.size:
		print("skipped %s: drawn at %dx%d, a new picture size would change its scale" % (ascii(pic)[1:-1], logical[0], logical[1]))
		return im.size, im.size
	out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
	where = {}
	for i, r in enumerate(rects):
		x, y, rw, rh = r
		out.paste(im.crop((x, y, x + rw, y + rh)), pos[i])
		where[r] = pos[i]
	for x, y, fw, fh, _, _ in table:
		where.setdefault((x, y, fw, fh), (0, 0))  # an empty frame has no pixels to keep
	new_table = [(where[(x, y, fw, fh)][0], where[(x, y, fw, fh)][1], fw, fh, px, py) for x, y, fw, fh, px, py in table]
	for (x, y, fw, fh, _, _), (nx, ny, _, _, _, _) in zip(table, new_table):
		if fw and fh and im.crop((x, y, x + fw, y + fh)).tobytes() != out.crop((nx, ny, nx + fw, ny + fh)).tobytes():
			raise hba_frames.frames_error("%s: a frame changed while repacking" % pic)
	if write:
		# both written beside, then moved into place, so a crash leaves no picture with the wrong frames
		pic_path, side_path = os.path.join(tree, pic), os.path.join(tree, side)
		out.save(pic_path + ".tmp", "PNG", compress_level=1)
		with open(side_path + ".tmp", "wb") as f:
			f.write(hba_frames.dumps(hba_frames.doc_of(w, h, new_table, (w, h))))
		os.replace(side_path + ".tmp", side_path)
		os.replace(pic_path + ".tmp", pic_path)
	return im.size, out.size


def packed(tree, pic, side):
	"""Problems of one sheet: frames closer than the gap, overlapping, or space a repack would save."""
	with open(os.path.join(tree, side), "rb") as f:
		doc = hba_frames.loads(side, f.read())
	with Image.open(os.path.join(tree, pic)) as im:
		size = im.size
	table, _ = hba_frames._check(side, doc, *size)
	rects = [r for r in dict.fromkeys((x, y, w, h) for x, y, w, h, _, _ in table) if r[2] and r[3]]
	for i, (x, y, w, h) in enumerate(rects):
		for x2, y2, w2, h2 in rects[i + 1:]:
			if x < x2 + w2 + GAP and x2 < x + w + GAP and y < y2 + h2 + GAP and y2 < y + h + GAP:
				return ["%s: frames %r and %r are closer than %d px" % (pic, (x, y, w, h), (x2, y2, w2, h2), GAP)]
	_, w, h = best_layout([(r[2], r[3]) for r in rects]) if rects else (None, size[0], size[1])
	return ["%s: %dx%d, compact would be %dx%d" % (pic, size[0], size[1], w, h)] if (max(w, h), w * h) < (max(size), size[0] * size[1]) else []


def main():
	p = argparse.ArgumentParser(description="Repack the tree's sheets compact with a 2 px gap.")
	p.add_argument("tree")
	g = p.add_mutually_exclusive_group()
	g.add_argument("--dry-run", action="store_true")
	g.add_argument("--verify", action="store_true")
	a = p.parse_args()
	before = after = changed = 0
	bad = []
	try:
		for pic, side in sheets(a.tree):
			if pic.startswith(KEEP):
				continue
			if a.verify:
				bad += packed(a.tree, pic, side)
				continue
			(w0, h0), (w1, h1) = repack_one(a.tree, pic, side, not a.dry_run)
			before += w0 * h0
			after += w1 * h1
			if (w0, h0) != (w1, h1):
				changed += 1
	except (hba_frames.frames_error, OSError, ValueError) as err:
		print("error: %s" % ascii(str(err)))
		return 1
	if a.verify:
		for b in bad[:30]:
			print("PROBLEM " + ascii(b)[1:-1])
		print("OK" if not bad else "FAILED: %d sheets" % len(bad))
		return 1 if bad else 0
	print("%s %d sheets changed; pixels %.1f M -> %.1f M" % ("would repack:" if a.dry_run else "repacked:", changed, before / 1e6, after / 1e6))
	return 0


if __name__ == "__main__":
	sys.exit(main())
