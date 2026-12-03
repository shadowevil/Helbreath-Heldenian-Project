"""HH-0316 (d-084): remove fish points that are not on fishing water, then renumber each map's points 0..n-1.

A point is kept when its own tile is water (tile 19) and the server can spawn a fish at it (fix_fish_points.
MapData.spawnable). The loader stores points by point_index and counts them,
so the kept points are renumbered without gaps.

Usage: remove_dry_fish_points.py --dry-run | (apply) | --verify
"""
import argparse
import re
import sys

from fix_fish_points import SIDECAR, MapData

LINE_RE = re.compile(
	rb"INSERT INTO \"map_fish_points\" \(\"map_name\", \"point_index\", \"x\", \"y\"\) "
	rb"VALUES \('([^']+)', (\d+), (\d+), (\d+)\);")


def on_water(mapdata, x, y):
	return mapdata.water[x + y * mapdata.sx] and mapdata.spawnable(x, y)


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("--dry-run", action="store_true")
	ap.add_argument("--verify", action="store_true")
	args = ap.parse_args()

	raw = SIDECAR.read_bytes()
	nl = b"\r\n" if b"\r\n" in raw else b"\n"
	lines = raw.split(nl)
	maps = {}
	for line in lines:
		m = LINE_RE.fullmatch(line.strip())
		if m:
			maps.setdefault(m.group(1).decode(), None)
	data = {name: MapData(name) for name in maps}

	if args.verify:
		bad = 0
		per_map = {}
		for line in lines:
			m = LINE_RE.fullmatch(line.strip())
			if not m:
				continue
			name = m.group(1).decode()
			per_map.setdefault(name, []).append((int(m.group(2)), int(m.group(3)), int(m.group(4))))
		for name, pts in sorted(per_map.items()):
			idx = sorted(p[0] for p in pts)
			dry = sum(1 for _, x, y in pts if not on_water(data[name], x, y))
			gaps = idx != list(range(len(idx)))
			print("%s: %d points, not on water %d, index gaps %s" % (name, len(pts), dry, gaps))
			bad += dry + (1 if gaps else 0)
		print("VERIFY", "OK" if bad == 0 else "FAILED")
		sys.exit(1 if bad else 0)

	out = []
	next_index = {}
	removed = {}
	for line in lines:
		m = LINE_RE.fullmatch(line.strip())
		if not m:
			out.append(line)
			continue
		name, idx, x, y = m.group(1).decode(), int(m.group(2)), int(m.group(3)), int(m.group(4))
		if not on_water(data[name], x, y):
			removed.setdefault(name, []).append((idx, x, y))
			continue
		new_idx = next_index.get(name, 0)
		next_index[name] = new_idx + 1
		out.append(line.replace(b"'%s', %d, " % (name.encode(), idx), b"'%s', %d, " % (name.encode(), new_idx), 1))

	for name in sorted(maps):
		for idx, x, y in removed.get(name, []):
			print("remove %s #%d (%d,%d)" % (name, idx, x, y))
		print("SUMMARY %s: removed %d, kept %d" % (name, len(removed.get(name, [])), next_index.get(name, 0)))
	if args.dry_run:
		print("dry run: nothing written")
		return
	SIDECAR.write_bytes(nl.join(out))
	print("applied")


if __name__ == "__main__":
	main()
