#!/usr/bin/env python
"""Write world.db's rows back into the SQL source directory (HH-0149).

world.db (the Schemata world database the server builds from 0001) -> <folder>/<table>.data.sql, one sidecar per
world table, in the folder world/tables.txt names. Only data is written: the structure is the model in code
(sources/server/db/world_model.cpp). A sidecar is rewritten only when its bytes change; an unchanged world.db
reproduces every sidecar byte for byte.

Format of a sidecar: one `INSERT INTO "<t>" (<columns>) VALUES (...);` per line, sorted by primary key (rowid if
there is none), columns in table order, blobs as X'hex', floats via repr(), newlines inside text rebuilt with
char(). An empty table has an empty sidecar. Other readers rely on this shape (tools/parchment_map,
sources/build_tools/gen_client_recipes.py): keep it.

Checks, before anything is written:
  - world.db holds exactly the tables world/tables.txt lists (besides Schemata's own __schemata_*, the
    database_environment stamp and sqlite_sequence). A table that is new in the model must be added to the list
    by hand, under its folder.
  - The list's order is compared with the one computed from world.db's foreign keys (parents_first over the
    tables sorted by folder, then name); when they differ, the list is rewritten in the computed order.
  - world.db ran the current 0001 (the checksum it recorded in __schemata_migrations). When it did not, it
    predates the current 0001: its rows cannot be told apart from older source content, and a sidecar write is
    refused ("predates the current 0001").
  - The sidecars still give the current 0001 (compared in world.db's table order). When they do not, a hand
    edit to a sidecar has not reached 0001 yet, and writing world.db's rows over it would lose it: the run
    refuses. build_databases.py settles which side wins.

world.db is opened read-only: immutable when nothing is beside it, mode=ro when a -wal is (so rows still in the
-wal are read). A -journal beside it (an interrupted write) is refused. This script never writes a .db.
Player data (player.db) is never extracted. The default world.db is game/server's (paths.databases.world in
server.json, or server.local.json when it sets it); pass --world to use another.

Usage:
    python extract_databases.py [--world FILE] [--dry-run]
    python extract_databases.py --check [--world FILE]     exit 1 when a sidecar or the list differs from world.db
build_databases.py uses its Plan (the same comparison, nothing written) to decide, with the sidecars and 0001,
what to write. Exit status: 0 ok (with --check: nothing differs), 1 otherwise.
"""

import argparse
import json
import os
import sqlite3
import sys
import urllib.parse

import build_world_seed as seed

HERE = os.path.dirname(os.path.abspath(__file__))
SERVER_DIR = os.path.normpath(os.path.join(HERE, "..", "..", "game", "server"))
NOT_CONTENT = {"sqlite_sequence", "database_environment"}


class ExtractError(Exception):
	pass


def strip_json_comments(text):
	"""server.json allows // and /* */ comments; drop them outside string literals."""
	out = []
	i, n = 0, len(text)
	in_string = False
	while i < n:
		c = text[i]
		if in_string:
			out.append(c)
			if c == "\\" and i + 1 < n:
				out.append(text[i + 1])
				i += 1
			elif c == '"':
				in_string = False
		elif c == '"':
			in_string = True
			out.append(c)
		elif text.startswith("//", i):
			while i < n and text[i] not in "\r\n":
				i += 1
			continue
		elif text.startswith("/*", i):
			end = text.find("*/", i + 2)
			i = n if end < 0 else end + 2
			continue
		else:
			out.append(c)
		i += 1
	return "".join(out)


def configured_world(server_dir=SERVER_DIR):
	"""paths.databases.world from server.local.json, else server.json, resolved against the server folder."""
	for name in ("server.local.json", "server.json"):
		path = os.path.join(server_dir, name)
		if not os.path.isfile(path):
			continue
		with open(path, "r", encoding="utf-8") as f:
			config = json.loads(strip_json_comments(f.read()) or "{}")
		value = config.get("paths", {}).get("databases", {}).get("world")
		if value:
			return os.path.normpath(os.path.join(server_dir, value))
	raise ExtractError("no paths.databases.world in %s/server.json; pass --world" % server_dir)


def open_ro(path):
	"""Read-only. Without a -wal beside it the file is complete, so it opens immutable, which creates nothing; with
	one, mode=ro reads the rows still in the -wal (immutable would skip them) and SQLite keeps the -wal/-shm.
	A -journal (a hot rollback journal: an interrupted write) needs a writer to recover it: refused."""
	if not os.path.isfile(path) or os.path.getsize(path) == 0:
		raise ExtractError("world database missing or empty: %s" % path)
	if os.path.exists(path + "-journal"):
		raise ExtractError("%s-journal exists (an interrupted write): start and stop the server, or open the database"
			" once with sqlite3, so SQLite recovers it; then run this again" % path)
	query = "mode=ro" if os.path.exists(path + "-wal") else "mode=ro&immutable=1"
	uri = "file:" + urllib.parse.quote(path.replace("\\", "/"), safe="/:") + "?" + query
	return sqlite3.connect(uri, uri=True)


def qident(name):
	return '"' + name.replace('"', '""') + '"'


def sql_literal(value):
	if value is None:
		return "NULL"
	if isinstance(value, int):
		return str(value)
	if isinstance(value, float):
		if value != value:
			raise ValueError("NaN cannot be represented")
		if value in (float("inf"), float("-inf")):
			return "9e999" if value > 0 else "-9e999"
		return repr(value)
	if isinstance(value, bytes):
		return "X'" + value.hex().upper() + "'"
	if isinstance(value, str):
		if "\x00" in value:
			raise ValueError("NUL character in text value")
		s = value.replace("'", "''")
		# Keep one row per line: newlines and CRs are rebuilt with char().
		s = s.replace("\r", "'||char(13)||'").replace("\n", "'||char(10)||'")
		return "'" + s + "'"
	raise TypeError("unsupported value type %r" % type(value))


def data_bytes(conn, table):
	"""The sidecar text of one table, encoded, and its row count."""
	info = conn.execute("PRAGMA table_info(%s)" % qident(table)).fetchall()
	cols = [r[1] for r in info]
	pk = [r[1] for r in sorted((r for r in info if r[5]), key=lambda r: r[5])]
	collist = ", ".join(qident(c) for c in cols)
	order = (" ORDER BY " + ", ".join(qident(c) for c in pk)) if pk else " ORDER BY rowid"
	prefix = "INSERT INTO %s (%s) VALUES (" % (qident(table), collist)
	lines = [prefix + ", ".join(sql_literal(v) for v in row) + ");"
		for row in conn.execute("SELECT %s FROM %s%s" % (collist, qident(table), order))]
	return (("\n".join(lines) + "\n") if lines else "").encode("utf-8"), len(lines)


def content_tables(conn):
	return sorted(r[0] for r in conn.execute("SELECT name FROM sqlite_master WHERE type = 'table'")
		if not r[0].startswith("__schemata_") and not r[0].startswith("sqlite_") and r[0] not in NOT_CONTENT)


def manifest_text(tables):
	"""world/tables.txt with its comment header kept and the table lines replaced."""
	with open(seed.MANIFEST, "r", encoding="ascii", newline="") as f:
		header = [l for l in f.read().split("\n") if l.startswith("#")]
	return "\n".join(header + ["%s/%s" % t for t in tables]) + "\n"


def compare(conn):
	"""Everything that differs between world.db and the source directory, written nowhere.
	Returns (the computed table order, or None when world/tables.txt lists exactly that order,
	{(kind, table): (bytes, rows)} of differing sidecars, counts)."""
	listed = seed.read_manifest()
	names = content_tables(conn)
	listed_names = [t for _, t in listed]
	missing = sorted(set(listed_names) - set(names))
	new = sorted(set(names) - set(listed_names))
	if missing or new:
		raise ExtractError("world.db and world/tables.txt list different tables: only in world.db %s; only in the list %s"
			" (a new model table goes into the list by hand, under its folder)" % (new or "-", missing or "-"))
	# parents_first over the tables sorted by folder, then name: the order today's list was made in, so an unchanged
	# world.db reproduces it (measured, HH-0149).
	by_name = sorted(listed, key=lambda t: (seed.SOURCE_KINDS.index(t[0]), t[1]))
	order = seed.parents_first(conn, by_name)
	changed = {}
	counts = {}
	for kind, table in listed:
		wanted, rows = data_bytes(conn, table)
		counts[table] = rows
		path = seed.sidecar_path(kind, table)
		current = None
		if os.path.isfile(path):
			with open(path, "rb") as f:
				current = f.read()
		if current != wanted:
			changed[(kind, table)] = (wanted, rows)
	return (order if order != listed else None), changed, counts


def recorded_seed_checksum(conn):
	"""The checksum world.db recorded for the 0001 it ran (complete), or None when it has no such record."""
	try:
		row = conn.execute("SELECT checksum, complete FROM __schemata_migrations WHERE id = ?", (seed.SEED_ID,)).fetchone()
	except sqlite3.Error:
		return None
	return row[0] if row is not None and row[1] == 1 else None


class Plan:
	"""What world.db would write into the source directory, computed without writing anything.
	order: the rewritten table list, or None when it already matches; changed: {(kind, table): (bytes, rows)} of the
	sidecars that differ; counts: {table: rows}; tables: the list the seed is then written in (world.db's foreign
	key order); recorded: the checksum of the 0001 world.db ran (None without a record); stale: that is not the
	current 0001's, so world.db predates it."""

	def __init__(self, world):
		conn = open_ro(world)
		try:
			self.order, self.changed, self.counts = compare(conn)
			self.recorded = recorded_seed_checksum(conn)
		finally:
			conn.close()
		self.world = world
		self.tables = self.order if self.order is not None else seed.read_manifest()
		current = seed.current_bytes()
		self.stale = current is None or self.recorded != seed.schemata_checksum(current)

	def sidecar_seed_bytes(self):
		"""The 0001 the sidecars on disk give, in world.db's table order (the S of build_databases.py)."""
		seed.world_tables()  # the list checked against the folders
		return seed.seed_bytes(self.tables)

	def stale_message(self):
		return ("world.db (%s) predates the current %s: it ran a 0001 with checksum %s, the current one has %s. Its rows"
			" differ from the sidecars, and an edit made in world.db cannot be told apart from newer source content."
			" Nothing written. If world.db holds edits to keep, run this from the source it was built from (that 0001);"
			" if it holds none, it is out of date and the server rebuilds it once it is removed (DEV)"
			% (self.world, seed.output_name(), self.recorded or "(none recorded)",
				seed.schemata_checksum(seed.current_bytes() or b"")))

	def files(self):
		"""[(label, path, bytes)] of every file the plan writes, list first."""
		out = []
		if self.order is not None:
			out.append(("world/tables.txt (order by foreign keys)", seed.MANIFEST, manifest_text(self.order).encode("ascii")))
		for (kind, table), (data, rows) in sorted(self.changed.items()):
			out.append(("%s/%s.data.sql (%d rows)" % (kind, table, rows), seed.sidecar_path(kind, table), data))
		return out

	def seed_bytes(self):
		"""The 0001 that world.db's rows give (the W of build_databases.py)."""
		return seed.seed_bytes(self.tables, {k: v[0] for k, v in self.changed.items()})


def apply_files(files):
	"""Write every file, in order. If one fails, every file already written gets its original bytes back (held in
	memory; one that did not exist is removed), so a failed run leaves the source as it was."""
	done = []
	try:
		for _label, path, data in files:
			original = None
			if os.path.isfile(path):
				with open(path, "rb") as f:
					original = f.read()
			seed.write_bytes(path, data)
			done.append((path, original))
	except BaseException as error:
		lost = []
		for path, original in reversed(done):
			try:
				if original is None:
					os.remove(path)
				else:
					seed.write_bytes(path, original)
			except OSError as restore_error:
				lost.append("%s (%s)" % (path, restore_error))
		if lost:
			raise ExtractError("a write failed (%s) and these files could not be put back as they were: %s"
				% (error, "; ".join(lost))) from error
		raise


def extract(world, dry_run=False, check=False, say=print):
	"""Bring the sidecars and the list in line with world.db. Returns the number of files that differ(ed).
	Refuses, before writing, a sidecar write when world.db predates the current 0001, or when the sidecars hold an
	edit that is not in 0001 yet (compared in world.db's table order, so a reordered list alone is no edit)."""
	plan = Plan(world)
	files = plan.files()
	say("extract: %s, %d tables, %d rows" % (world, len(plan.counts), sum(plan.counts.values())))
	if plan.changed and not check:
		if plan.stale:
			raise ExtractError(plan.stale_message())
		if seed.current_bytes() != plan.sidecar_seed_bytes():
			raise ExtractError("the sidecars hold an edit that is not in %s yet, and world.db differs too: writing"
				" world.db over them would lose it. Nothing written. Run build_databases.py, which settles which side"
				" wins" % seed.output_name())
	verb = "differs" if check else ("would write" if dry_run else "wrote")
	for label, _path, _data in files:
		say("  %s %s" % (verb, label))
	differing = len(files)
	if check and plan.stale:
		say("  differs: world.db ran a 0001 with checksum %s, not the current one" % (plan.recorded or "(none recorded)"))
		differing += 1
	if not (dry_run or check):
		apply_files(files)
	if not differing:
		say("  every sidecar and world/tables.txt already match world.db, and it ran the current 0001")
	return differing


def main():
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument("--world", help="the world.db to read (default: game/server's, from server.json)")
	mode = ap.add_mutually_exclusive_group()
	mode.add_argument("--dry-run", action="store_true", help="report what would be written; write nothing")
	mode.add_argument("--check", action="store_true", help="exit 1 when anything differs; write nothing")
	args = ap.parse_args()
	try:
		world = os.path.abspath(args.world) if args.world else configured_world()
		differing = extract(world, args.dry_run, args.check)
	except (ExtractError, seed.SeedError, OSError, sqlite3.Error, ValueError, TypeError) as error:
		print("extract_databases: ERROR: %s" % error)
		return 1
	return 1 if args.check and differing else 0


if __name__ == "__main__":
	sys.exit(main())
