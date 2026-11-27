"""Take a consistent snapshot of SQLite databases into a named set.

    python db_snapshot.py save --label LABEL --file PATH [--out DIR]
    python db_snapshot.py save --label LABEL --schemas hb_player [hb_world ...] [--source DIR] [--out DIR]

Prints `saved set: <name>` on success. A set is <out>/<name>/sqlite/<file name>, each made with sqlite3's
backup API from a read-only connection, so it is consistent and holds what is still in the -wal.
--file snapshots exactly that file. --schemas maps names to files in --source (default game/server/db):
hb_player -> player.db, hb_world -> world.db, hb_gamedata -> gamedata.db, hb_logistics -> logistics.db.
The source is only read; nothing is written under game/. --out must lie under .claude/scratch
(default .claude/scratch/db_snapshots, gitignored); never the system temp folder.
"""

import argparse
import os
import re
import sqlite3
import sys
import time

repo_root = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
scratch_root = os.path.join(repo_root, ".claude", "scratch")
default_source = os.path.join(repo_root, "game", "server", "db")
default_out = os.path.join(scratch_root, "db_snapshots")
schema_files = {"hb_player": "player.db", "hb_world": "world.db", "hb_gamedata": "gamedata.db",
                "hb_logistics": "logistics.db"}
label_pattern = re.compile(r"^[A-Za-z0-9_.-]+$")


def read_only_uri(path):
	# With no -wal/-shm beside the file nothing is writing: immutable=1 reads it without leaving sidecars.
	idle = not (os.path.exists(path + "-wal") or os.path.exists(path + "-shm"))
	return "file:{}?mode=ro{}".format(os.path.abspath(path).replace("\\", "/"), "&immutable=1" if idle else "")


def copy_database(source_path, target_path):
	source = sqlite3.connect(read_only_uri(source_path), uri=True, timeout=30.0)
	try:
		target = sqlite3.connect(target_path)
		try:
			source.backup(target)
		finally:
			target.close()
	finally:
		source.close()


def require_scratch(out):
	inside = os.path.normcase(os.path.realpath(scratch_root)) + os.sep
	if not (os.path.normcase(os.path.realpath(out)) + os.sep).startswith(inside):
		raise SystemExit("--out must be under {}: {}".format(scratch_root, ascii(out)))


def save(label, sources, out):
	"""`sources` is a list of database file paths; each is copied under its own file name."""
	if not label_pattern.match(label):
		raise SystemExit("label must be [A-Za-z0-9_.-]: {}".format(ascii(label)))
	require_scratch(out)
	for path in sources:
		if not os.path.isfile(path):
			raise SystemExit("missing {}".format(ascii(path)))
	set_name = "{}-{}".format(time.strftime("%Y%m%d-%H%M%S"), label)
	target = os.path.join(out, set_name, "sqlite")
	os.makedirs(target)
	for path in sources:
		copy_database(path, os.path.join(target, os.path.basename(path)))
	return set_name


def main():
	parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
	sub = parser.add_subparsers(dest="command", required=True)
	save_parser = sub.add_parser("save")
	save_parser.add_argument("--label", required=True)
	which = save_parser.add_mutually_exclusive_group(required=True)
	which.add_argument("--file", help="snapshot exactly this database file")
	which.add_argument("--schemas", nargs="+", help="snapshot these schemas from --source")
	save_parser.add_argument("--source", default=default_source)
	save_parser.add_argument("--out", default=default_out)
	args = parser.parse_args()
	if args.file:
		sources = [args.file]
	else:
		unknown = [schema for schema in args.schemas if schema not in schema_files]
		if unknown:
			raise SystemExit("unknown schema {}; known: {}".format(ascii(unknown[0]), ", ".join(sorted(schema_files))))
		sources = [os.path.join(args.source, schema_files[schema]) for schema in args.schemas]
	print("saved set: {}".format(save(args.label, sources, args.out)))


if __name__ == "__main__":
	try:
		main()
	except (OSError, sqlite3.Error) as error:
		print("db_snapshot failed: {}".format(ascii(str(error))), file=sys.stderr)
		sys.exit(1)
