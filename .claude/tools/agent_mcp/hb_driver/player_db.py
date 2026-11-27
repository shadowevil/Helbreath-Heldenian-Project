"""Read a character's position from player.db, and write it under the test.md guard.

The databases are SQLite (HH-0143): game/server/db/player.db (or the file HB_PLAYER_DB names) holds
`characters`, whose key is `character_name` and whose position is `map_name, map_x, map_y` (there is no
numeric id and no direction column); map names are validated against `maps.map_name` in world.db
(or HB_WORLD_DB). Reads open the file read-only. The one write opens it read-write, by URI with
mode=rw, so a wrong path never creates an empty database.

The one write is test.md's exception, and write_position() refuses unless EVERY condition holds:
0. no server holds the file. The server opens player.db at boot and keeps it open until shutdown, so a
   running server always leaves player.db-wal / player.db-shm beside it, and a cleanly stopped one removes
   both. Checked by stat before this module opens any connection, and only on a WAL-mode file (header
   bytes 18-19). The UPDATE then takes BEGIN EXCLUSIVE (the main guard: nothing else can hold the file
   while it runs), re-checks for a -shm (the backstop) and rolls back unless exactly one row changed.
   With the server stopped no in-memory copy of the character exists to overwrite the write, and
   nothing can log in until the transaction commits; that is why no log proof is needed (HH-0188);
1. the character was created by this tooling on this identity's account (identity file + a DB
   join on accounts.account_name), and it is not the user's account;
2. the UPDATE is a compare-and-swap: it matches the row only while map_name, map_x and map_y still equal
   what was read in step 1, inside the exclusive transaction;
3. a db_snapshot.py set of the file being written exists first - taken here from `snapshot_label`
   (db_snapshot.py --file <that path>), or named by `snapshot_set` and checked on disk;
4. the row is re-read after the UPDATE and must equal the target.
Only characters.map_name, map_x, map_y, one row, UPDATE only. Stop the server first (a graceful stop saves
the online players); the row read here is the "before".
"""

import os
import re
import sqlite3
import subprocess
import sys

from . import common

player_file = "player.db"  # the default file name under game/server/db
snapshot_timeout_s = 300.0
set_name_pattern = re.compile(r"saved set: (\S+)")
label_pattern = re.compile(r"^[A-Za-z0-9_.-]+$")


def _uri(path, mode):
	return "file:{}?mode={}".format(os.path.abspath(path).replace("\\", "/"), mode)


def sidecars(path):
	"""The -wal / -shm files that exist beside a database: a server (or a reader) holds it."""
	return [path + suffix for suffix in ("-wal", "-shm") if os.path.exists(path + suffix)]


class db_connection:
	"""player.db and world.db by path. Every method opens, uses and closes its own connection."""

	def __init__(self, player_path=None, world_path=None):
		db_dir = os.path.join(common.server_dir, "db")
		self.path = os.path.abspath(player_path or os.environ.get("HB_PLAYER_DB") or os.path.join(db_dir, player_file))
		self.world_path = os.path.abspath(world_path or os.environ.get("HB_WORLD_DB") or os.path.join(db_dir, "world.db"))

	def _run(self, path, mode, sql, params):
		if not os.path.isfile(path):
			raise common.flow_error("no database file {}".format(path))
		conn = sqlite3.connect(_uri(path, mode), uri=True, timeout=5.0)
		try:
			cursor = conn.execute(sql, params)
			return cursor.fetchall()
		except sqlite3.Error as error:
			raise common.flow_error("sqlite failed on {}: {}".format(os.path.basename(path), error))
		finally:
			conn.close()

	def _read_mode(self, path):
		# With no -wal/-shm beside it nothing is writing; immutable=1 reads without leaving sidecars behind
		# (a plain read-only open of a WAL database leaves both), so a later write's guard is not tripped.
		return "ro&immutable=1" if not sidecars(path) else "ro"

	def read(self, sql, params=()):
		return self._run(self.path, self._read_mode(self.path), sql, params)

	def world(self, sql, params=()):
		return self._run(self.world_path, self._read_mode(self.world_path), sql, params)

	def update(self, sql, params=(), expect_rows=1):
		"""Run one UPDATE that must change exactly `expect_rows` rows, else roll back and raise.

		BEGIN EXCLUSIVE (after locking_mode=EXCLUSIVE) is the main guard: while it is held nothing else can
		open the file for reading or writing, and it fails if something already holds a lock. The -shm
		check that follows is the backstop for an idle server, which a lock alone may not reveal. Our own
		exclusive WAL connection creates a -wal but never a -shm, so the re-check looks for the -shm only.
		"""
		if not os.path.isfile(self.path):
			raise common.flow_error("no database file {}".format(self.path))
		conn = sqlite3.connect(_uri(self.path, "rw"), uri=True, timeout=5.0, isolation_level=None)
		try:
			conn.execute("PRAGMA locking_mode=EXCLUSIVE")
			conn.execute("BEGIN EXCLUSIVE")
			try:
				self.require_unused(("-shm",))
				count = conn.execute(sql, params).rowcount
				if count != expect_rows:
					raise common.flow_error("write changed {} row(s), expected {}; rolled back".format(count, expect_rows))
				conn.execute("COMMIT")
			except BaseException:
				try:
					conn.execute("ROLLBACK")
				except sqlite3.Error:
					pass  # the original error is the one to report
				raise
			return count
		except sqlite3.Error as error:
			raise common.flow_error("sqlite failed on {}: {}".format(os.path.basename(self.path), error))
		finally:
			conn.close()

	def require_unused(self, suffixes=("-wal", "-shm")):
		"""Refuse unless the file is a WAL database (header bytes 18, 19 == 2, so sidecars mean a holder)
		with none of `suffixes` beside it. A rollback-journal file shows no holder, so it cannot be vouched for."""
		if not os.path.isfile(self.path):
			raise common.flow_error("no database file {}".format(self.path))
		with open(self.path, "rb") as handle:
			header = handle.read(100)
		if len(header) < 100 or header[18] != 2 or header[19] != 2:
			raise common.flow_error("refused: {} is not a WAL-mode SQLite file, so an idle server cannot be told "
			                        "from a stopped one".format(self.path))
		held = [self.path + suffix for suffix in suffixes if os.path.exists(self.path + suffix)]
		if held:
			raise common.flow_error("refused: {} is in use ({} exist); stop the server first".format(
				self.path, ", ".join(os.path.basename(path) for path in held)))


def _checked_name(name):
	if not re.fullmatch(r"[A-Za-z0-9]{1,10}", name or ""):
		raise common.flow_error("not a valid character name: {!r}".format(name))
	return name


def character_row(db, name):
	"""{id, account} for a character name, or None. `id` is the stored character_name (the table's key)."""
	rows = db.read("SELECT character_name, account_name FROM characters WHERE character_name = ?", (_checked_name(name),))
	if not rows:
		return None
	return {"id": rows[0][0], "account": rows[0][1]}


def map_name(db, map_ref):
	"""A world.db map name, validated against maps.map_name."""
	if not re.fullmatch(r"[A-Za-z0-9_]{1,31}", str(map_ref)):
		raise common.flow_error("not a valid map name: {!r}".format(map_ref))
	rows = db.world("SELECT map_name FROM maps WHERE map_name = ?", (str(map_ref),))
	if not rows:
		raise common.flow_error("no map {!r} in world.db maps".format(map_ref))
	return rows[0][0]


def read_position(db, name):
	"""{character_id, account, map, x, y} from player.db characters."""
	row = character_row(db, name)
	if row is None:
		raise common.flow_error("no character named {!r} in {}".format(name, player_file))
	rows = db.read("SELECT map_name, map_x, map_y FROM characters WHERE character_name = ?", (row["id"],))
	return {"character_id": row["id"], "account": row["account"], "map": rows[0][0], "x": int(rows[0][1]),
	        "y": int(rows[0][2])}


def take_snapshot(label, db):
	"""db_snapshot.py save of the very file `db` will write. Returns the set name."""
	if not label_pattern.match(label):
		raise common.flow_error("snapshot label must be [A-Za-z0-9_.-]: {!r}".format(label))
	command = [sys.executable, common.db_snapshot_script, "save", "--label", label, "--file", db.path,
	           "--out", common.backups_dir]
	result = subprocess.run(command, capture_output=True, text=True, timeout=snapshot_timeout_s)
	match = set_name_pattern.search(result.stdout or "")
	if result.returncode != 0 or not match:
		raise common.flow_error("db_snapshot.py save failed: {}".format((result.stderr or result.stdout).strip()))
	set_name = match.group(1)
	check_snapshot(set_name, db)
	return set_name


def check_snapshot(set_name, db):
	"""Raise unless <backups_dir>/<set>/sqlite/<name of db's file> exists and is non-empty."""
	if not re.fullmatch(r"[A-Za-z0-9_.-]+", set_name or ""):
		raise common.flow_error("not a snapshot set name: {!r}".format(set_name))
	dump = os.path.join(common.backups_dir, set_name, "sqlite", os.path.basename(db.path))
	if not os.path.isfile(dump) or os.path.getsize(dump) == 0:
		raise common.flow_error("snapshot set {} has no {} copy at {}".format(set_name, os.path.basename(db.path), dump))
	return dump


def write_position(db, ident, name, map_ref, x, y, snapshot_label=None, snapshot_set=None):
	"""Move a throwaway character while the server is stopped. See the module docstring for every guard."""
	# 0. nothing holds the file (before any connection of ours exists)
	db.require_unused()
	# 1. ours, and not the user's
	if not ident.created_character(name):
		raise common.flow_error("refused: {!r} was not created by this tooling on identity {}".format(name, ident.path))
	row = character_row(db, name)
	if row is None:
		raise common.flow_error("refused: no character {!r} in {}".format(name, player_file))
	if not row["account"] or row["account"].lower() != ident.account.lower() or row["account"].lower() in ("shadowevil",):
		raise common.flow_error("refused: {!r} belongs to account {!r}, not the identity's {!r}".format(
			name, row["account"], ident.account))
	current = read_position(db, name)
	# 3. a snapshot first
	if snapshot_set:
		check_snapshot(snapshot_set, db)
	elif snapshot_label:
		snapshot_set = take_snapshot(snapshot_label, db)
	else:
		raise common.flow_error("refused: pass snapshot_label (a db_snapshot.py set is taken) or snapshot_set")
	# 2. the write: only while the row is still what was read
	target_name = map_name(db, map_ref)
	db.update("UPDATE characters SET map_name = ?, map_x = ?, map_y = ? "
	          "WHERE character_name = ? AND map_name IS ? AND map_x IS ? AND map_y IS ?",
	          (target_name, int(x), int(y), row["id"], current["map"], current["x"], current["y"]))
	# 4. re-read
	after = read_position(db, name)
	if (after["map"], after["x"], after["y"]) != (target_name, int(x), int(y)):
		raise common.flow_error("write did not land: re-read {} after writing {}".format(
			after, (target_name, x, y)))
	return {"before": current, "after": after, "snapshot_set": snapshot_set}
