"""HH-0313: move fish points whose 3x3 jitter area has no valid water tile.

A point is spawnable when at least one tile of its 3x3 area passes the server's
get_is_water (tile id 19, outside the edge band x<14, x>=sx-16, y<12, y>=sy-14).
Unspawnable points move to the nearest tile whose whole 3x3 area is valid water.
Candidates with a walkable non-water tile within 2 tiles are preferred (so a
player can stand on land and fish); falls back to the nearest valid tile.

Usage: fix_fish_points.py --dry-run | (apply) | --verify
"""
import argparse
import math
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SIDECAR = ROOT / "sources" / "database" / "mapinfo" / "map_fish_points.data.sql"
MAPDIR = ROOT / "staged" / "shared" / "mapdata"
LOG_DIR = ROOT / ".claude" / "scratch" / "tools" / "bulk"
LINE_RE = re.compile(
	rb"(INSERT INTO \"map_fish_points\" \(\"map_name\", \"point_index\", \"x\", \"y\"\) "
	rb"VALUES \('([^']+)', (\d+), )(\d+), (\d+)(\);)")


class MapData:
	def __init__(self, name):
		data = (MAPDIR / (name + ".amd")).read_bytes()
		header = data[:256].replace(b"\x00", b" ").decode("latin-1")
		toks = re.split(r"[=\s]+", header)
		vals = {}
		for i, t in enumerate(toks):
			for key in ("MAPSIZEX", "MAPSIZEY", "TILESIZE"):
				if t.startswith(key) and i + 1 < len(toks):
					vals[key] = int(toks[i + 1])
		self.sx, self.sy, ts = vals["MAPSIZEX"], vals["MAPSIZEY"], vals["TILESIZE"]
		self.water = [False] * (self.sx * self.sy)
		self.blocked = [False] * (self.sx * self.sy)
		for i in range(self.sx * self.sy):
			rec = data[256 + i * ts:256 + (i + 1) * ts]
			self.water[i] = struct.unpack_from("<h", rec, 0)[0] == 19
			self.blocked[i] = (rec[8] & 0x80) != 0

	def is_water(self, x, y):
		if x < 14 or x >= self.sx - 16 or y < 12 or y >= self.sy - 14:
			return False
		return self.water[x + y * self.sx]

	def area(self, x, y):
		return [(x + dx, y + dy) for dy in (-1, 0, 1) for dx in (-1, 0, 1)]

	def spawnable(self, x, y):
		return any(self.is_water(a, b) for a, b in self.area(x, y))

	def full_area(self, x, y):
		return all(self.is_water(a, b) for a, b in self.area(x, y))

	def land_near(self, x, y):
		for dy in range(-2, 3):
			for dx in range(-2, 3):
				a, b = x + dx, y + dy
				if 0 <= a < self.sx and 0 <= b < self.sy:
					i = a + b * self.sx
					if not self.water[i] and not self.blocked[i]:
						return True
		return False


def read_points():
	raw = SIDECAR.read_bytes()
	pts = {}
	for m in LINE_RE.finditer(raw):
		pts.setdefault(m.group(2).decode(), {})[int(m.group(3))] = (int(m.group(4)), int(m.group(5)))
	return raw, pts


def plan(pts):
	"""Returns {map: [(idx, old, new, dist, land_ok)]} and per-map stats."""
	changes = {}
	for name, plist in pts.items():
		md = MapData(name)
		taken = {p for p in plist.values() if md.spawnable(*p)}
		cands = [(x, y) for y in range(md.sy) for x in range(md.sx) if md.full_area(x, y)]
		out = []
		for idx in sorted(plist):
			old = plist[idx]
			if md.spawnable(*old):
				continue
			best = None
			for c in cands:
				if c in taken:
					continue
				d = math.hypot(c[0] - old[0], c[1] - old[1])
				land = md.land_near(*c)
				key = (not land, d, c[1], c[0])
				if best is None or key < best[0]:
					best = (key, c, d, land)
			if best is None:
				print("ERROR: no candidate for %s %d" % (name, idx))
				sys.exit(1)
			taken.add(best[1])
			out.append((idx, old, best[1], best[2], best[3]))
		changes[name] = out
	return changes


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("--dry-run", action="store_true")
	ap.add_argument("--verify", action="store_true")
	args = ap.parse_args()
	raw, pts = read_points()

	if args.verify:
		bad = 0
		for name, plist in sorted(pts.items()):
			md = MapData(name)
			un = [i for i, p in plist.items() if not md.spawnable(*p)]
			dup = len(plist) - len(set(plist.values()))
			print("%s: %d points, unspawnable %d, duplicate positions %d" % (name, len(plist), len(un), dup))
			bad += len(un) + dup
		print("VERIFY", "OK" if bad == 0 else "FAILED")
		sys.exit(1 if bad else 0)

	changes = plan(pts)
	lines = []
	for name in sorted(changes):
		ch = changes[name]
		for idx, old, new, d, land in ch:
			lines.append("%s #%d: %s -> %s dist %.1f%s" % (
				name, idx, old, new, d, "" if land else " (no walkable land within 2)"))
		mx = max((c[3] for c in ch), default=0)
		lines.append("SUMMARY %s: moved %d of %d, max distance %.1f" % (name, len(ch), len(pts[name]), mx))
	text = "\n".join(lines)
	print(text)
	if args.dry_run:
		LOG_DIR.mkdir(parents=True, exist_ok=True)
		(LOG_DIR / "fix_fish_points_dry_run.log").write_text(text + "\n", encoding="utf-8")
		return

	newpos = {(n, i): new for n, ch in changes.items() for i, _, new, _, _ in ch}

	def repl(m):
		key = (m.group(2).decode(), int(m.group(3)))
		if key not in newpos:
			return m.group(0)
		x, y = newpos[key]
		return m.group(1) + b"%d, %d" % (x, y) + m.group(6)

	SIDECAR.write_bytes(LINE_RE.sub(repl, raw))
	print("applied")


if __name__ == "__main__":
	main()
