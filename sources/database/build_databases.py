#!/usr/bin/env python
"""Write world.db's content back into the source and regenerate the seed migration (HH-0149).

The world content's source of truth is this directory: the <folder>/<table>.data.sql sidecars, which
build_world_seed.py turns into world/data/0001_seed_world_content.sql, which deploy ships and the server's
Schemata ensure runs once into a new world.db. An edit can be made at either end:
  - in a sidecar, by hand: run this script to regenerate 0001 (not build_world_seed.py alone while a world.db
    exists: that leaves the world.db built from the old 0001, which this script then refuses as stale unless its
    rows equal the sidecars);
  - in world.db (tools/, or by hand): run this script, which writes world.db's rows back into the sidecars
    (extract_databases.py) and regenerates 0001.

Which side wins is decided from three seeds, all computed in memory before anything is written: B, the current
0001; S, what the sidecars on disk give; W, what world.db's rows would give (both in world.db's table order).
world.db records the checksum of the 0001 it ran (Schemata's __schemata_migrations); when that is B's:
  S == B                   nothing was edited by hand: world.db's rows are written back, 0001 becomes W
  S != B, W == B           a hand edit, world.db unchanged since B: the sidecars win, 0001 becomes S
  S != B, W == S           the sidecars already hold world.db's rows: 0001 becomes S
  S != B, W != B, W != S   both sides were edited: refused, nothing written
When world.db ran another 0001 than B (it predates the current one: 0001 was regenerated since, or the source
changed under it, as on a branch switch), its rows cannot be told apart from older source content: only W == S is
accepted (0001 becomes S); anything else is refused, nothing written. With no world.db, 0001 becomes S.

A world.db whose recorded 0001 is not the one the run leaves behind refuses that file at boot. So the run then
also deletes world.db when it is a DEV database (its database_environment stamp); the next server start rebuilds
it from the new 0001 - deploy the server first so game/server/migrations/world/ holds the new file. These are
refused before anything is written:
  - a TEST or PROD world.db (it needs a new migration, never a rewritten 0001), also with --keep-world;
  - a world.db without a database_environment stamp;
  - a world.db to delete with a -wal, -shm or -journal beside it: it is open (STOP THE SERVER FIRST) or was not
    closed cleanly.
Then world.db is moved aside (world.db.delete<pid>, the path printed first). On Windows that fails while anything
holds the file open, and the run is refused with nothing written; on Linux a rename succeeds while the file is
open, so there the -wal/-shm/-journal check is the only guard, and it misses a holder in rollback-journal mode
that has nothing pending. The planned files are written in this order: world/tables.txt, the sidecars, 0001,
each via a temp file and a rename. If one fails, every file already written gets its original bytes back and
world.db is moved back. Last, the moved-aside world.db is deleted. --dry-run prints the same plan and stops there.
With a world.db present the table order is always its foreign keys' (a hand reorder of world/tables.txt is
rewritten, not honoured). The script never writes into a .db and never touches player.db.

Usage:
    python build_databases.py [--world FILE] [--keep-world]   plan, then write and (DEV) delete world.db
    python build_databases.py --dry-run [--world FILE]        print the plan only
    python build_databases.py --check [--world FILE]          exit 1 when 0001 is not what the sidecars give, or
                                                              (when world.db exists) a sidecar or world/tables.txt
                                                              differs from world.db, or world.db ran another 0001
The default world.db is game/server's (paths.databases.world in server.json / server.local.json).
Exit status: 0 ok, 1 refused or (with --check) out of date.
"""

import argparse
import os
import sqlite3
import sys

import build_world_seed as seed
import extract_databases as ex

LIVE_FILES = ("-wal", "-shm", "-journal")


class Refused(Exception):
	pass


def world_channel(world):
	conn = ex.open_ro(world)
	try:
		row = conn.execute("SELECT channel FROM database_environment").fetchone()
	except sqlite3.Error:
		row = None
	finally:
		conn.close()
	if row is None:
		raise Refused("%s has no database_environment stamp; it is not a world.db this script can judge" % world)
	return row[0]


def judge_world(extract, base, notes, writes):
	"""The new 0001 when world.db exists (see the table in the module docstring); adds to notes and writes."""
	sidecars = extract.sidecar_seed_bytes()
	from_world = extract.seed_bytes()
	order_files = [f for f in extract.files() if f[1] == seed.MANIFEST]
	if extract.stale:
		if from_world != sidecars:
			raise Refused(extract.stale_message())
		notes.append("world.db ran an older 0001 than the current one, but its rows equal the sidecars: nothing to"
			" write back")
		writes += order_files
		return sidecars
	if sidecars == base:
		writes += extract.files()
		return from_world
	if from_world == base:
		notes.append("the sidecars hold a hand edit and world.db is unchanged since 0001: the sidecars win, world.db's"
			" rows are not written back")
		writes += order_files
		return sidecars
	if from_world == sidecars:
		notes.append("the sidecars already hold world.db's rows")
		writes += order_files
		return sidecars
	raise Refused("both the sidecars (a hand edit not in 0001 yet) and world.db were edited since 0001. Nothing written,"
		" and world.db still holds its edits. Make the two sides agree first: move the sidecar edit aside and undo it"
		" (world.db's edits are then written back; reapply the sidecar edit after), or make the same edit in world.db"
		" too; then run this again")


def make_plan(world, keep_world):
	"""(notes, writes [(label, path, bytes)], delete path or None), or Refused. Reads only."""
	notes = []
	writes = []
	base = seed.current_bytes()
	tables = seed.world_tables()  # the list, checked against the folders
	extract = ex.Plan(world) if os.path.isfile(world) else None
	if extract is None:
		notes.append("no world.db at %s: 0001 from the sidecars, in the order world/tables.txt gives" % world)
		new = seed.seed_bytes(tables)
	else:
		notes.append("world.db %s: %d tables, %d rows" % (world, len(extract.counts), sum(extract.counts.values())))
		new = judge_world(extract, base, notes, writes)
	if new != base:
		writes.append((seed.output_name(), seed.OUTPUT, new))
	delete = None
	if extract is not None and seed.schemata_checksum(new) != extract.recorded:
		channel = world_channel(world)
		if channel != "DEV":
			raise Refused("%s is a %s world.db and did not run the 0001 this leaves behind; it refuses a changed 0001:"
				" supersede the content with a new migration instead" % (world, channel))
		if keep_world:
			notes.append("world.db is kept (--keep-world): it refuses the new 0001 until it is deleted")
		else:
			live = [os.path.basename(world + s) for s in LIVE_FILES if os.path.exists(world + s)]
			if live:
				raise Refused("%s would be deleted but is open or was not closed cleanly (%s): stop the server, then"
					" run this again" % (world, ", ".join(live)))
			delete = world
	return notes, writes, delete


def print_plan(notes, writes, delete):
	for note in notes:
		print(note)
	print("plan:")
	for label, _path, _data in writes:
		print("  write %s" % label)
	if delete:
		print("  delete %s (DEV; the next server start rebuilds it from the new 0001 - deploy the server first)" % delete)
	if not writes and not delete:
		print("  nothing to do: the sidecars, world/tables.txt and 0001 already agree")


def run(world, dry_run, keep_world):
	notes, writes, delete = make_plan(world, keep_world)
	print_plan(notes, writes, delete)
	if dry_run:
		print("dry run: nothing written or deleted")
		return 0
	aside = None
	if delete:
		aside = "%s.delete%d" % (delete, os.getpid())
		print("moving %s aside to %s (if this run is killed, the old world.db is there)" % (delete, aside))
		try:
			os.rename(delete, aside)
		except OSError as error:
			raise Refused("%s cannot be moved aside (%s): is the server or a tool holding it?" % (delete, error))
	try:
		ex.apply_files(writes)
	except BaseException as error:
		if aside:
			try:
				os.rename(aside, delete)
			except OSError as back_error:
				raise ex.ExtractError("%s; and moving the old world.db back failed too (%s): it is %s - rename it to %s"
					" by hand" % (error, back_error, aside, delete)) from error
		raise
	if aside:
		try:
			os.remove(aside)
		except OSError as error:
			print("build_databases: ERROR: everything is written, but %s (the old world.db) could not be deleted (%s):"
				" delete it by hand before the server starts" % (aside, error))
			return 1
	print("done")
	return 0


def check(world):
	differing = 0
	if seed.current_bytes() != seed.seed_bytes():
		print("check: %s is not what the sidecars give; run build_databases.py" % seed.output_name())
		differing += 1
	else:
		print("check: %s is current" % seed.output_name())
	if os.path.isfile(world):
		differing += ex.extract(world, check=True)
	else:
		print("check: world.db rows SKIPPED: no world.db at %s" % world)
	return 1 if differing else 0


def main():
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument("--world", help="the world.db (default: game/server's, from server.json)")
	ap.add_argument("--keep-world", action="store_true", help="never delete world.db, even when 0001 changes")
	mode = ap.add_mutually_exclusive_group()
	mode.add_argument("--dry-run", action="store_true", help="print the plan; write and delete nothing")
	mode.add_argument("--check", action="store_true", help="exit 1 when anything is out of date")
	args = ap.parse_args()
	try:
		world = os.path.abspath(args.world) if args.world else ex.configured_world()
		if args.check:
			return check(world)
		return run(world, args.dry_run, args.keep_world)
	except Refused as refusal:
		print("build_databases: REFUSED (nothing written): %s" % refusal)
		return 1
	except (ex.ExtractError, seed.SeedError, OSError, sqlite3.Error, ValueError, TypeError) as error:
		print("build_databases: ERROR: %s" % error)
		return 1


if __name__ == "__main__":
	sys.exit(main())
