"""Test the conversion of the asset tree to .hba archives (HH-0609).

Usage:
	python hba_pack.py pack    <tree> <out> [--level 9] [--jobs N] [--only a,b] [--single] [--raw-audio] [--prev <folder>]
	python hba_pack.py verify  <tree> <out> [--jobs N] [--only a,b] [--single]
	python hba_pack.py unpack  <archive.hba> <folder>
	python hba_pack.py list    <archive.hba>
	python hba_pack.py measure <tree> [--jobs N]
	python hba_pack.py manifest <tree> [--only a,b]
	python hba_pack.py selftest

pack: one archive per folder of the tree. Every PNG has <name>.frames.json beside it (hba_frames.py) and is stored as
a spritesheet entry: raw RGBA pixels, its frame table and its logical size; a PNG without one is an error, and the
.frames.json itself is not stored. A WAV is stored as the whole file (audio entry), everything else as it is (data
entry). Each entry is zstd compressed when that makes it smaller. Entry paths are the tree's, with the folder and the extension. The archive lists
its own entries; manifest.json files are not stored. general/master.json names the archives.
manifest: writes <pack>/manifest.json, the size and sha256 of every file of the pack (the .frames.json files included),
our hash table for finding what changed. Other manifest.json files in a pack are left as they are and not listed.
verify: opens each archive with a separate reader and compares every entry with the tree: pixels, frame tables, bytes,
sizes, nothing missing, nothing extra; then reports a pack manifest that differs from the tree.
unpack writes pictures as PNG and each spritesheet's frame table as its .frames.json.
measure: zlib 1, zlib 6 and zstd levels over the same raw bytes.
Reads the tree, writes only <out> or <folder>, and manifest only <tree>/<pack>/manifest.json. Exit 0 when all is well, 1 on a difference, 2 on a usage error.
"""

import argparse
import concurrent.futures
import hashlib
import io
import itertools
import json
import os
import struct
import sys
import tempfile
import time
import wave
import zlib

import zstandard
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hba_format as hba
import hba_frames
import xxh3
import xxh3_fast

Image.MAX_IMAGE_PIXELS = None
MASTER = "general/master.json"
MANIFEST = "manifest.json"
ENTRY_KEYS = ".entries"
KEY_FORMAT = 1  # raise it when load() or the entry encoding changes, so no old entry is reused
_frames = {}


def frames_of(tree):
	"""hba_frames.build of the tree, once per process."""
	if tree not in _frames:
		_frames[tree] = hba_frames.build(tree)
	return _frames[tree]


def load(tree, rel):
	"""(entry type, meta bytes, raw bytes) of one file of the tree."""
	full = os.path.join(tree, rel)
	ext = os.path.splitext(rel)[1].lower()
	if ext == ".png":
		with Image.open(full) as im:
			if im.mode not in ("RGBA", "RGB", "P", "L", "LA"):
				raise hba.hba_error("%s: picture mode %s is not 8 bits per channel" % (rel, im.mode))
			w, h = im.size
			if not (0 < w <= 0xFFFF and 0 < h <= 0xFFFF):
				raise hba.hba_error("%s: %dx%d does not fit the format" % (rel, w, h))
			raw = im.convert("RGBA").tobytes()
		sheet = frames_of(tree).get(rel)
		if sheet is None:
			raise hba.hba_error("%s: no %s beside it (every picture has frames)" % (rel, hba_frames.SUFFIX))
		return hba.SPRITESHEET, hba_frames.meta(w, h, *sheet), raw
	with open(full, "rb") as f:
		raw = f.read()
	if ext == ".wav":
		with wave.open(io.BytesIO(raw)) as a:
			return hba.AUDIO, struct.pack("<IHHI", a.getframerate(), a.getnchannels(), 0, a.getnframes()), raw
	return hba.DATA, b"", raw


def encode_file(job):
	tree, rel, level, raw_audio = job
	type_, meta, raw = load(tree, rel)
	return hba.encode(rel, type_, meta, raw, level, not (raw_audio and type_ == hba.AUDIO))


def compare_open(tree, rel, a):
	try:
		got = a.read(rel)
	except KeyError:
		return "%s: not in the archive" % rel
	except hba.hba_error as err:
		return str(err)
	want = load(tree, rel)
	if got != want:
		return "%s: %s differs" % (rel, next(n for n, x, y in zip(("type", "size or format", "content"), got, want) if x != y))
	return None


def compare_group(job):
	tree, rels, path = job
	with hba.archive(path) as a:
		return [p for p in (compare_open(tree, r, a) for r in rels) if p]


def measure_file(job):
	tree, rel = job
	raw = load(tree, rel)[2]
	out = {"raw": (len(raw), 0.0, 0.0)}
	for name, pack, unpack in CODECS:
		t0 = time.perf_counter()
		c = pack(raw)
		t1 = time.perf_counter()
		if unpack(c) != raw:
			raise hba.hba_error("%s: %s does not round trip" % (rel, name))
		out[name] = (len(c), t1 - t0, time.perf_counter() - t1)
	return out


def zstd_codec(level):
	return "zstd %d" % level, lambda b: zstandard.ZstdCompressor(level=level).compress(b), lambda c: zstandard.ZstdDecompressor().decompress(c)


CODECS = [("zlib 1", lambda b: zlib.compress(b, 1), zlib.decompress), ("zlib 6", lambda b: zlib.compress(b, 6), zlib.decompress),
	zstd_codec(3), zstd_codec(9), zstd_codec(19)]


def files_of(tree, folder):
	out = []
	for base, dirs, names in os.walk(os.path.join(tree, folder)):
		dirs.sort()
		for n in names:
			rel = os.path.relpath(os.path.join(base, n), tree).replace(os.sep, "/")
			if n != MANIFEST and not n.endswith(hba_frames.SUFFIX):  # our hash table; carried by its picture's entry
				out.append(rel)
	return sorted(out)


def groups(tree, only, single):
	"""[(archive name, its files)]; refuses loose files in the tree's root."""
	if not os.path.isfile(os.path.join(tree, MASTER)):
		raise hba.hba_error("%s is missing" % MASTER)
	names = sorted(os.listdir(tree))
	loose = [n for n in names if not os.path.isdir(os.path.join(tree, n))]
	if loose:
		raise hba.hba_error("loose files in the tree's root: %s" % ", ".join(loose))
	with open(os.path.join(tree, MASTER), encoding="utf-8") as f:
		packs = sorted(json.load(f)["packs"])
	if packs != names:
		raise hba.hba_error("%s names %s, the tree holds %s" % (MASTER, packs, names))
	if only:
		unknown = set(only) - set(names)
		if unknown:
			raise hba.hba_error("no such folder: %s" % ", ".join(sorted(unknown)))
		names = [n for n in names if n in only]
	g = [(n, files_of(tree, n)) for n in names]
	return [("data", sorted(itertools.chain.from_iterable(f for _, f in g)))] if single else g


def ordered(pool, fn, jobs, ahead):
	"""pool.map with at most `ahead` results waiting, so memory stays bounded."""
	jobs, pending = iter(jobs), []
	try:
		while True:
			while len(pending) < ahead:
				try:
					pending.append(pool.submit(fn, next(jobs)))
				except StopIteration:
					break
			if not pending:
				return
			yield pending.pop(0).result()
	finally:
		for p in pending:
			p.cancel()


def pack_manifest(tree, pack):
	"""The manifest a pack should have: every file but manifest.json files, with size and sha256."""
	files = {}
	for base, dirs, names in os.walk(os.path.join(tree, pack)):
		dirs.sort()
		for n in sorted(names):
			if n == MANIFEST:
				continue
			full = os.path.join(base, n)
			with open(full, "rb") as f:
				blob = f.read()
			files[os.path.relpath(full, os.path.join(tree, pack)).replace(os.sep, "/")] = {"size": len(blob), "sha256": hashlib.sha256(blob).hexdigest()}
	doc = {"format": 2, "pack": pack, "files": dict(sorted(files.items()))}
	return (json.dumps(doc, indent="\t") + "\n").encode("utf-8")


def manifest_problems(tree, pack):
	path = os.path.join(tree, pack, MANIFEST)
	if not os.path.isfile(path):
		return ["%s/%s: missing (run manifest)" % (pack, MANIFEST)]
	try:
		with open(path, "rb") as f:
			have = json.loads(f.read())["files"]
		if not isinstance(have, dict):
			raise ValueError("files is not an object")
	except (OSError, ValueError, KeyError, TypeError) as err:
		return ["%s/%s: unreadable (%s)" % (pack, MANIFEST, err)]
	want = json.loads(pack_manifest(tree, pack))["files"]
	changed = sorted(k for k in set(have) | set(want) if have.get(k) != want.get(k))
	return ["%s/%s: %d files differ from the tree, e.g. %s" % (pack, MANIFEST, len(changed), ", ".join(changed[:3]))] if changed else []


def write_manifest(tree, pack, blob):
	"""Writes a pack's manifest.json from pack_manifest's bytes."""
	# written beside and moved into place: a truncating open of general/manifest.json failed on Windows
	# with Errno 22 (2026-12-01, cause unknown) where this replace works, and no half manifest is left
	path = os.path.join(tree, pack, MANIFEST)
	try:
		with open(path + ".tmp", "wb") as f:
			f.write(blob)
		os.replace(path + ".tmp", path)
	except OSError:
		if os.path.exists(path + ".tmp"):
			os.remove(path + ".tmp")   # never left in the pack, where it would be listed and packed
		raise


def cmd_manifest(a):
	for name, _ in groups(a.tree, a.only, False):
		blob = pack_manifest(a.tree, name)
		write_manifest(a.tree, name, blob)
		print("%-15s %5d files" % (name, len(json.loads(blob)["files"])))
	return 0


def source_key(tree, rel):
	"""sha256 of everything an entry is encoded from: its file, and for a picture its .frames.json."""
	h = hashlib.sha256()
	paths = [rel] + ([rel[:-4] + hba_frames.SUFFIX] if rel.lower().endswith(".png") else [])
	for p in paths:
		try:
			with open(os.path.join(tree, p), "rb") as f:
				h.update(hashlib.sha256(f.read()).digest())
		except FileNotFoundError:
			raise hba.hba_error("%s: no %s beside it (every picture has frames)" % (rel, hba_frames.SUFFIX) if p != rel else "%s: not in the tree" % rel)
	return h.hexdigest()


def read_entry_keys(archive_path, params):
	"""{rel: source key} the archive was packed from, or None when the sidecar is missing, was written for other
	encoding settings, or does not belong to this very archive (its footer differs)."""
	try:
		with open(archive_path + ENTRY_KEYS, encoding="ascii") as f:
			doc = json.load(f)
		with hba.archive(archive_path) as arc:
			footer = arc.footer.hex()
	except (OSError, ValueError, hba.hba_error):
		return None
	if not isinstance(doc, dict) or doc.get("format") != 1 or doc.get("params") != params or doc.get("footer") != footer or not isinstance(doc.get("entries"), dict):
		return None
	return doc["entries"]


def write_entry_keys(archive_path, params, keys):
	with hba.archive(archive_path) as arc:
		footer = arc.footer.hex()
	with open(archive_path + ENTRY_KEYS, "w", encoding="ascii", newline="\n") as f:
		json.dump({"format": 1, "params": params, "footer": footer, "entries": keys}, f, sort_keys=True, indent=0)


def incremental_entries(pool, a, rels, keys, old, old_keys, redone):
	"""The archive's entries in order: unchanged ones are taken from the old archive as stored, the rest are encoded.
	redone collects the paths that were encoded."""
	todo = [r for r in rels if old_keys.get(r) != keys[r] or old.find(r) is None]
	redone.extend(todo)
	encoded = ordered(pool, encode_file, ((a.tree, r, a.level, a.raw_audio) for r in todo), a.jobs * 4)
	changed = set(todo)
	for r in rels:
		yield next(encoded) if r in changed else old.stored_entry(r)


def cmd_pack(a):
	"""Pack the tree into a.out. With a.prev (a folder of earlier archives) an entry whose source key is unchanged since
	that archive was packed is reused as stored; the rest are encoded. The result equals a full pack (build_archives
	--full and omitting --prev both encode everything). The sidecar keys are not kept for --single."""
	os.makedirs(a.out, exist_ok=True)
	prev = getattr(a, "prev", None)
	if prev and os.path.normcase(os.path.abspath(prev)) == os.path.normcase(os.path.abspath(a.out)):
		raise hba.hba_error("--prev must not be the output folder")
	params = "key format %d zstandard %s level %d raw_audio %d" % (KEY_FORMAT, zstandard.__version__, a.level, a.raw_audio)
	total = 0
	with concurrent.futures.ProcessPoolExecutor(a.jobs) as pool:
		for name, rels in groups(a.tree, a.only, a.single):
			t = time.perf_counter()
			out_path = os.path.join(a.out, name + ".hba")
			keys = {} if a.single else {r: source_key(a.tree, r) for r in rels}
			old_path = os.path.join(prev, name + ".hba") if prev and not a.single else None
			old_keys = read_entry_keys(old_path, params) if old_path else None
			redone = []
			if old_keys is None:
				redone.extend(rels)
				count, shared, size = hba.write_archive(out_path, ordered(pool, encode_file, ((a.tree, r, a.level, a.raw_audio) for r in rels), a.jobs * 4))
			else:
				with hba.archive(old_path) as old:
					count, shared, size = hba.write_archive(out_path, incremental_entries(pool, a, rels, keys, old, old_keys, redone))
			if not a.single:
				write_entry_keys(out_path, params, keys)
			disk = sum(os.path.getsize(os.path.join(a.tree, r)) for r in rels)
			total += size
			note = ", %d encoded, %d reused" % (len(redone), count - len(redone)) if old_keys is not None else ""
			print("%-15s %5d entries, %3d shared, tree %7.1f MB -> %7.1f MB, %5.1f s%s" % (name, count, shared, disk / 1e6, size / 1e6, time.perf_counter() - t, note))
			if old_keys is not None and redone:
				print("  encoded: " + ascii(", ".join(redone[:8]) + (" ..." if len(redone) > 8 else ""))[1:-1])
			sys.stdout.flush()
	print("total %.1f MB" % (total / 1e6))
	return 0


def cmd_verify(a):
	bad = []
	expected = groups(a.tree, a.only, a.single)
	with concurrent.futures.ProcessPoolExecutor(a.jobs) as pool:
		for name, rels in expected:
			t = time.perf_counter()
			path = os.path.join(a.out, name + ".hba")
			try:
				with hba.archive(path) as arc:
					here = arc.paths()
					problems = ["%s: in the archive, not in the tree" % p for p in sorted(set(here) - set(rels))]
			except (hba.hba_error, OSError) as err:
				problems = ["%s: %s" % (name, err)]
				here = []
			else:
				chunks = [(a.tree, rels[i::a.jobs * 4], path) for i in range(a.jobs * 4)]
				problems += list(itertools.chain.from_iterable(pool.map(compare_group, chunks)))
			bad += problems
			print("%-15s %5d entries, %5d files, %d problems, %.1f s" % (name, len(here), len(rels), len(problems), time.perf_counter() - t))
			sys.stdout.flush()
	for name, _ in groups(a.tree, a.only, False):
		bad += manifest_problems(a.tree, name)
	stray = [f for f in os.listdir(a.out) if f.endswith(".hba") and f[:-4] not in [n for n, _ in expected]] if not a.only else []
	bad += ["%s: not one of the tree's archives" % f for f in stray]
	for b in bad[:50]:
		print("PROBLEM " + ascii(b)[1:-1])
	print("OK" if not bad else "FAILED: %d problems" % len(bad))
	return 1 if bad else 0


def cmd_unpack(a):
	if os.path.isdir(a.folder) and os.listdir(a.folder):
		raise hba.hba_error("%s is not empty" % a.folder)
	with hba.archive(a.archive) as arc:
		for p in arc.paths():
			type_, meta, raw = arc.read(p)
			out = os.path.join(a.folder, *p.split("/"))
			if os.path.exists(out):
				raise hba.hba_error("%s: two paths differ only in case" % p)
			os.makedirs(os.path.dirname(out), exist_ok=True)
			if type_ in (hba.IMAGE, hba.SPRITESHEET):
				w, h = struct.unpack_from("<2H", meta)
				Image.frombytes("RGBA", (w, h), raw).save(out, "PNG", compress_level=1)
				if type_ == hba.SPRITESHEET:
					if not p.endswith(".png"):
						raise hba.hba_error("%s: a spritesheet entry whose path does not end in .png" % p)
					side = out[:-4] + hba_frames.SUFFIX
					if os.path.exists(side):
						raise hba.hba_error("%s: two paths differ only in case" % p)
					with open(side, "wb") as f:
						sw, sh, table, logical = hba_frames.unmeta(meta)
						f.write(hba_frames.dumps(hba_frames.doc_of(sw, sh, table, logical)))
			else:
				with open(out, "wb") as f:
					f.write(raw)
		print("%d entries" % len(arc.paths()))
	return 0


def cmd_list(a):
	with hba.archive(a.archive) as arc:
		for p, type_, stored, raw in arc.sizes():
			print("%-11s %10d %10d  %s" % (hba.TYPE_NAMES[type_], stored, raw, ascii(p)[1:-1]))
	return 0


def cmd_measure(a):
	with concurrent.futures.ProcessPoolExecutor(a.jobs) as pool:
		for name, rels in groups(a.tree, None, False):
			tot = {}
			for r in ordered(pool, measure_file, ((a.tree, x) for x in rels), a.jobs * 4):
				for k, v in r.items():
					o = tot.get(k, (0, 0.0, 0.0))
					tot[k] = tuple(x + y for x, y in zip(o, v))
			print("%-15s " % name + ", ".join("%s %.1f MB (%.1f/%.1f s)" % (k, v[0] / 1e6, v[1], v[2]) for k, v in tot.items()))
			sys.stdout.flush()
	print("seconds are pack/unpack CPU time added up over the files")
	return 0


def cmd_selftest(a):
	fails = []

	def check(ok, what):
		if not ok:
			fails.append(what)

	src = bytes((i * 131 + (i >> 7) * 17) & 255 for i in range(6000))
	for n in list(range(0, 520)) + [1023, 1024, 1025, 1026, 1087, 1088, 1089, 2047, 2048, 2049, 4097, 6000]:
		check(xxh3_fast.xxh3_128(src[:n]) == xxh3.xxh3_128(src[:n]) and xxh3_fast.xxh3_64(src[:n]) == xxh3.xxh3_64(src[:n]), "xxh3 length %d" % n)
	big = src * 900
	check(xxh3_fast.xxh3_128(big) == xxh3.xxh3_128(big), "xxh3 large")
	for p in ("", "/a", "a/", "a//b", "a/../b", "./a", "a\\b", "c:x", "a/nul.txt", "CON .txt", "a.", "a ", "a\x01", "com¹"):
		check(hba.invalid_path_reason(p) is not None, "path %r accepted" % p)
	for p in ("a", "a/b.png", "general/master.json", "console", "é/x"):
		check(hba.invalid_path_reason(p) is None, "path %r refused" % p)
	table = [(0, 0, 4, 2, -2, -1), (4, 0, 4, 2, 0, 0), (0, 2, 8, 2, 32767, -32768)]
	sheet_meta = hba_frames.meta(8, 4, table, (16, 6))
	check(hba_frames.unmeta(sheet_meta) == (8, 4, table, (16, 6)) and len(sheet_meta) == 12 + 12 * len(table), "frame table round trip")
	sized = hba_frames.doc_of(8, 4, table, (16, 6))
	check(hba_frames._check("t", sized, 8, 4) == (table, (16, 6)) and hba_frames.dumps(hba_frames.loads("t", hba_frames.dumps(sized))) == hba_frames.dumps(sized), "logical size round trip")
	check("logical_size" not in hba_frames.doc_of(8, 4, table, (8, 4)), "logical size written when it is the picture's")
	for bad in (sheet_meta[:-1], sheet_meta + b"x"):
		try:
			hba_frames.unmeta(bad)
			check(False, "frame table of a wrong size accepted")
		except hba_frames.frames_error:
			pass
	good_doc = {"format": 1, "frames": [list(f) for f in table]}
	check(hba_frames._check("t", good_doc, 8, 4) == (table, (8, 4)), "frames file refused")
	text = hba_frames.dumps(good_doc)
	check(hba_frames.dumps(hba_frames.loads("t", text)) == text, "frames file layout round trip")
	for what, doc in (("frame outside the picture", dict(good_doc, frames=[[6, 0, 4, 2, 0, 0]])), ("pivot outside i16", dict(good_doc, frames=[[0, 0, 1, 1, 32768, 0]])),
			("names (they belong in general/config)", dict(good_doc, sets={"a": [0, 1]})), ("unknown key", dict(good_doc, extra=1)), ("bool frame", dict(good_doc, frames=[[True, 0, 1, 1, 0, 0]]))):
		try:
			hba_frames._check("t", doc, 8, 4)
			check(False, what + " accepted")
		except hba_frames.frames_error:
			pass
	try:
		hba_frames.loads("t", b'{"format": 1, "format": 1}')
		check(False, "a key given twice accepted")
	except hba_frames.frames_error:
		pass
	os.makedirs(a.scratch, exist_ok=True)
	with tempfile.TemporaryDirectory(dir=a.scratch) as d:
		path = os.path.join(d, "t.hba")
		items = [("e/%03d" % i, hba.DATA, b"", src[:i * 37 % 900]) for i in range(60)] + [("pic", hba.IMAGE, struct.pack("<4H", 8, 4, 8, 4), src[:128]), ("sheet", hba.SPRITESHEET, sheet_meta, src[:128]),
			("same", hba.DATA, b"", src[:800]), ("same2", hba.DATA, b"", src[:800]), ("flat", hba.DATA, b"", bytes(5000))]
		make = lambda: [hba.encode(*i, 9) for i in items]
		n, shared, _ = hba.write_archive(path, make())
		check(n == len(items) and shared >= 1, "counts")
		with hba.archive(path) as arc:
			for p, t, m, r in items:
				check(arc.read(p) == (t, m, r), "read " + p)
			check(arc.find("nope") is None, "found a missing path")
		good = open(path, "rb").read()
		hba.write_archive(path, make())
		check(open(path, "rb").read() == good, "not reproducible")

		def refused(data, arc_same_ok=False):
			with open(path, "wb") as f:
				f.write(data)
			try:
				with hba.archive(path) as arc:
					# a changed byte zstd ignores is fine: what is read must never be wrong
					for p, t, m, r in items:
						if arc.read(p) != (t, m, r):
							return False
					return arc_same_ok
			except hba.hba_error:
				return True
			except KeyError:
				return False
			return False

		# a wrong record or header under a right trailer hash: only the record checks can refuse it
		trailer_o, _, _, _ = hba.FOOTER.unpack(good[-hba.FOOTER_SIZE:])
		head = hba.HEADER.unpack(good[:hba.HEADER_SIZE])
		path_o, index_o = head[12], head[14]

		def resealed(at, value):
			b = bytearray(good)
			b[at:at + len(value)] = value
			b[-hba.FOOTER_SIZE + 8:-8] = xxh3_fast.digest_128(bytes(b[trailer_o:-hba.FOOTER_SIZE]))
			return bytes(b)

		for what, at, value in (("content hash", 0, b"x" * 16), ("name hash", 16, b"x" * 8), ("data offset", 24, b"\xff" * 8), ("data offset", 24, b"\x88"),
				("stored size", 32, b"\xff" * 8), ("raw size", 40, b"\xff" * 8), ("path offset", 48, b"\xff" * 4), ("path length", 52, b"\xff\xff"),
				("type", 54, b"\x07"), ("flags", 56, b"\x02"), ("meta size", 62, b"\xff" * 4), ("nonce", 66, b"\x01"), ("reserved", 78, b"\x01")):
			check(refused(resealed(index_o + 5 * hba.RECORD_SIZE + at, value)), "record with a wrong %s accepted" % what)
		check(refused(resealed(path_o, b"/")), "record with a bad path accepted")
		empty = os.path.join(d, "t.hba")
		hba.write_archive(empty, [])
		with hba.archive(empty) as arc:
			check(arc.paths() == [] and arc.find("a") is None, "empty archive")
		with open(path + ".tmp", "wb") as f:
			f.write(b"not ours")
		try:
			hba.write_archive(path, make())
			check(False, "wrote over a standing .tmp")
		except FileExistsError:
			check(open(path + ".tmp", "rb").read() == b"not ours", "removed a .tmp it did not create")
		os.remove(path + ".tmp")
		used = bytearray(len(good))
		with open(path, "wb") as f:
			f.write(good)
		with hba.archive(path) as arc:
			for _, _, _, off, stored, *_ in arc._records:
				used[off:off + stored] = b"\1" * stored
		for i in range(len(good)):
			blob_pad = hba.HEADER_SIZE <= i < trailer_o and not used[i]
			free = 8 <= i < 24 or blob_pad or i == 4  # the uuid, padding and the minor version are not covered
			if not free and i % a.every == 0 or i < hba.HEADER_SIZE and not free:
				check(refused(good[:i] + bytes([good[i] ^ 0x40]) + good[i + 1:], bool(used[i])), "byte %d changed and accepted" % i)
		for cut in (1, 16, 32, 100, len(good) // 2, len(good) - 10):
			check(refused(good[:-cut]), "cut by %d and accepted" % cut)
		check(refused(good + b"x"), "a byte added and accepted")
		for what, bad in (("twice", [hba.encode("a", 0, b"", b"1", 9), hba.encode("a", 0, b"", b"2", 9)]), ("path", [hba.encode("a/../b", 0, b"", b"1", 9)])):
			try:
				hba.write_archive(os.path.join(d, "bad.hba"), bad)
				check(False, what + " accepted")
			except hba.hba_error:
				check(os.listdir(d) == ["t.hba"], what + " left files")
	with tempfile.TemporaryDirectory(dir=a.scratch) as d:
		tree = os.path.join(d, "tree")
		for pack in ("one", "general"):
			os.makedirs(os.path.join(tree, pack, "s"))
			for i in range(8):
				with open(os.path.join(tree, pack, "s", "f%d.txt" % i), "wb") as f:
					f.write(b"%s entry %d " % (pack.encode(), i) * 100)
		with open(os.path.join(tree, MASTER), "w", encoding="utf-8") as f:
			json.dump({"packs": {"one": {"archive": "one.hba"}, "general": {"archive": "general.hba"}}}, f)
		pack_args = lambda out, prev: argparse.Namespace(tree=tree, out=os.path.join(d, out), only=None, single=False, jobs=1, level=9, raw_audio=False, prev=prev and os.path.join(d, prev))
		cmd_pack(pack_args("first", None))
		with open(os.path.join(tree, "one", "s", "f3.txt"), "ab") as f:
			f.write(b"changed")
		os.remove(os.path.join(tree, "one", "s", "f4.txt"))
		with open(os.path.join(tree, "one", "s", "new.txt"), "wb") as f:
			f.write(b"new" * 40)
		cmd_pack(pack_args("inc", "first"))
		cmd_pack(pack_args("full", None))
		for n in ("one.hba", "general.hba", "one.hba" + ENTRY_KEYS, "general.hba" + ENTRY_KEYS):
			check(open(os.path.join(d, "inc", n), "rb").read() == open(os.path.join(d, "full", n), "rb").read(), "incremental pack differs from a full pack: " + n)
	for f in fails[:20]:
		print("FAIL " + f)
	print("selftest " + ("ok" if not fails else "FAILED: %d" % len(fails)))
	return 1 if fails else 0


def main():
	p = argparse.ArgumentParser(description="Test the conversion of the asset tree to .hba archives.")
	sub = p.add_subparsers(dest="cmd", required=True)
	half = max(1, (os.cpu_count() or 2) // 2)
	for name, fn in (("pack", cmd_pack), ("verify", cmd_verify), ("measure", cmd_measure), ("manifest", cmd_manifest)):
		s = sub.add_parser(name)
		s.set_defaults(fn=fn)
		s.add_argument("tree")
		if name != "manifest":
			s.add_argument("--jobs", type=int, default=half)
		if name in ("pack", "verify"):
			s.add_argument("out")
			s.add_argument("--single", action="store_true")
		if name != "measure":
			s.add_argument("--only", type=lambda t: t.split(","), default=None)
		if name == "pack":
			s.add_argument("--level", type=int, default=9)
			s.add_argument("--raw-audio", action="store_true")
			s.add_argument("--prev", default=None, help="folder of earlier archives (with their .entries files): unchanged entries are reused from them")
	s = sub.add_parser("unpack")
	s.set_defaults(fn=cmd_unpack)
	s.add_argument("archive")
	s.add_argument("folder")
	s = sub.add_parser("list")
	s.set_defaults(fn=cmd_list)
	s.add_argument("archive")
	s = sub.add_parser("selftest")
	s.set_defaults(fn=cmd_selftest)
	s.add_argument("--scratch", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", ".claude", "scratch", "hba_selftest"))
	s.add_argument("--every", type=int, default=7)
	a = p.parse_args()
	if getattr(a, "jobs", 1) < 1:
		p.error("--jobs must be at least 1")
	try:
		return a.fn(a)
	except (hba.hba_error, hba_frames.frames_error, OSError, EOFError, KeyError, ValueError, wave.Error, zstandard.ZstdError, concurrent.futures.BrokenExecutor) as err:
		print("error: %s" % ascii(str(err)))
		return 1


if __name__ == "__main__":
	sys.exit(main())
