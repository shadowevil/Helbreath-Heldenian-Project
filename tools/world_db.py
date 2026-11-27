"""Where the tools find the world database (HH-0149).

The world content (items, NPCs, shops, drops, maps, ...) lives in the server's world.db: paths.databases.world in
game/server/server.json (server.local.json when it sets it), resolved against game/server. The environment
variable HB_WORLD_DB, when set, names another file (a scratch copy, for example).

An edit a tool makes lands in world.db only. Write it back into the source of truth with
    python sources/database/build_databases.py
(stop the server first), which updates the sidecars and the seed migration; see sources/database/README.md.

Use from a tool in tools/<name>/:
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from world_db import open_world, world_db_path
"""

import os
import sqlite3
import sys
import urllib.parse

_DATABASE_DIR = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "sources", "database")
if _DATABASE_DIR not in sys.path:
	sys.path.insert(0, _DATABASE_DIR)

import extract_databases  # noqa: E402  (sources/database: the one reader of server.json's database paths)


def world_db_path():
	"""Absolute path of the world.db the tools open: HB_WORLD_DB, else the server's configured world.db."""
	override = os.environ.get("HB_WORLD_DB")
	if override:
		return os.path.abspath(override)
	return extract_databases.configured_world()


def required_world_db_path():
	"""world_db_path() for a tool that cannot run without it: when no world.db is configured, one clean message on
	stderr and exit 1 (run from master_app.py, only that tool's thread ends)."""
	try:
		return world_db_path()
	except (extract_databases.ExtractError, OSError, ValueError) as error:
		print("world_db: cannot tell which world.db to open: %s. Set HB_WORLD_DB to the world.db file to use."
			% error, file=sys.stderr)
		raise SystemExit(1)


def open_world(path=None, read_only=False):
	"""Open world.db (default: world_db_path()). Never creates a file: a wrong path is an error, not a new empty DB.
	The tables are the server's Schemata model; tools change rows, never the structure."""
	path = path or world_db_path()
	uri = "file:" + urllib.parse.quote(str(path).replace("\\", "/"), safe="/:") + ("?mode=ro" if read_only else "?mode=rw")
	return sqlite3.connect(uri, uri=True)
