"""Build the client's .hba archives from the asset tree (HH-0609), the step before deploy.

Usage:
	python build_archives.py [--tree <staged/client/data>] [--out <build/hba/client>] [--jobs N] [--full] [--check-manifests]

The tree (staged/client/data, the source of truth) holds one folder per pack and general/master.json; each pack
folder carries manifest.json, the size and sha256 of every file in it. A pack is packed again only when its
manifest.json changed since the last build (the stamp beside the archive). Packing again is per entry: the
<archive>.entries file beside each archive keeps the source hash of every entry; an entry whose hash is
unchanged is copied as stored from the old archive and only new or changed ones are encoded (--full encodes
everything). A manifest that no longer matches its pack's files is rewritten from the tree first and named in
the output, to be committed with the change (--check-manifests stops the build instead). Each archive is written to <out>/.tmp first and moved into place, so a failed pack never leaves a half archive. Archives in <out> that no
pack names are removed. The client reads only these archives (user, 2026-12-01: "we can drop the uncompressed
loading in favor of only using compressed format").

Reads the tree and writes <out>, plus any stale manifest.json in the tree. Exit 0 when every archive is current, 1 on a problem.
"""

import argparse
import hashlib
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import hba_format as hba  # noqa: E402
import hba_pack  # noqa: E402

REPO = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
STAMP = ".stamp"


def stamp_of(tree, pack, level):
	with open(os.path.join(tree, pack, hba_pack.MANIFEST), "rb") as f:
		return "level %d manifest %s\n" % (level, hashlib.sha256(f.read()).hexdigest())


def read_text(path):
	try:
		with open(path, encoding="ascii") as f:
			return f.read()
	except OSError:
		return None


def main():
	p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
	p.add_argument("--tree", default=os.path.join(REPO, "staged", "client", "data"))
	p.add_argument("--out", default=os.path.join(REPO, "build", "hba", "client"))
	p.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) // 2))
	p.add_argument("--level", type=int, default=9)
	p.add_argument("--full", action="store_true", help="encode every entry again instead of reusing the unchanged ones")
	p.add_argument("--check-manifests", action="store_true", help="fail on a stale manifest instead of rewriting it")
	a = p.parse_args()
	try:
		packs = [name for name, _ in hba_pack.groups(a.tree, None, False)]
	except hba.hba_error as err:
		print("archives: %s" % err)
		return 1
	problems = []
	for name in packs:
		stale = hba_pack.manifest_problems(a.tree, name)
		if not stale:
			continue
		if a.check_manifests:
			problems += stale
			continue
		# the manifest only records the tree, so a stale one is rewritten here (user, 2026-12-07: "Shouldn't the
		# manifest be generated when we repack? Avoids the issue of manifests not being updated")
		try:
			hba_pack.write_manifest(a.tree, name, hba_pack.pack_manifest(a.tree, name))
		except OSError as err:
			problems.append("%s/%s: could not be rewritten (%s)" % (name, hba_pack.MANIFEST, err))
			continue
		print("archives: rewrote %s/%s (%s) - commit it with the change" % (ascii(name)[1:-1], hba_pack.MANIFEST, ascii(stale[0])[1:-1]))
	with open(os.path.join(a.tree, hba_pack.MASTER), encoding="utf-8") as f:
		named = {name: entry.get("archive") for name, entry in json.load(f)["packs"].items()}
	problems += ["%s: pack %s names archive %s, the build writes %s.hba" % (hba_pack.MASTER, n, named[n], n)
		for n in packs if named[n] != n + ".hba"]
	if problems:
		for m in problems:
			print("archives: " + ascii(m)[1:-1])
		print("archives: FAILED - run without --check-manifests to rewrite stale manifests, or: python sources/build_tools/hba/hba_pack.py manifest %s" % a.tree)
		return 1
	tmp = os.path.join(a.out, ".tmp")
	os.makedirs(tmp, exist_ok=True)
	built = 0
	for name in packs:
		archive = os.path.join(a.out, name + ".hba")
		want = stamp_of(a.tree, name, a.level)
		if os.path.isfile(archive) and read_text(archive + STAMP) == want:
			continue
		args = argparse.Namespace(tree=a.tree, out=tmp, only=[name], single=False, jobs=a.jobs, level=a.level, raw_audio=False, prev=None if a.full else a.out)
		try:
			failed = hba_pack.cmd_pack(args) != 0
		except (hba.hba_error, hba_pack.hba_frames.frames_error, OSError, ValueError) as err:
			print("archives: %s" % ascii(str(err))[1:-1])
			failed = True
		if failed:
			print("archives: FAILED packing %s" % name)
			return 1
		if os.path.exists(archive + STAMP):
			os.remove(archive + STAMP)
		os.replace(os.path.join(tmp, name + ".hba"), archive)
		os.replace(os.path.join(tmp, name + ".hba" + hba_pack.ENTRY_KEYS), archive + hba_pack.ENTRY_KEYS)
		with open(archive + STAMP, "w", encoding="ascii", newline="\n") as f:
			f.write(want)
		built += 1
	for n in sorted(os.listdir(a.out)):
		stem = next((n[:-len(s)] for s in (".hba" + STAMP, ".hba" + hba_pack.ENTRY_KEYS, ".hba") if n.endswith(s)), None)
		if stem is not None and stem not in packs:
			os.remove(os.path.join(a.out, n))
			print("archives: removed %s (no pack of that name)" % n)
	print("archives: %d of %d packed, the rest current (%s)" % (built, len(packs), a.out))
	return 0


if __name__ == "__main__":
	sys.exit(main())
