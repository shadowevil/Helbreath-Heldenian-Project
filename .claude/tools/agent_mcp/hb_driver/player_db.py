"""Read a character's position from player.db, and write it under the test.md guard.

The databases are SQLite (HH-0143): game/server/db/player.db (or the file HB_PLAYER_DB names) holds
`characters`, whose key is `character_name` and whose position is `map_name, map_x, map_y` (there is no
numeric id and no direction column); map names are validated against `maps.map_name` in world.db
(or HB_WORLD_DB). Reads open the file read-only. The one write opens it read-write, by URI with
mode=rw, so a wrong path never creates an empty database.

The one write is test.md's exception, and write_position() refuses unless EVERY condition holds:
0. no server holds the file: neither player.db-wal nor player.db-shm exists beside it (checked by stat
   before this module opens any connection, and only on a WAL-mode file (header bytes 18-19); a cleanly
   stopped server removes both. The UPDATE then takes BEGIN EXCLUSIVE, re-checks for a -shm, and rolls
   back unless exactly one row changed);
1. the character was created by this tooling on this identity's account (identity file + a DB
   join on accounts.account_name), and it is not the user's account;
2. it is logged out: a logout_proof from server_logs.wait_logout_saved, no `player entered:` for it
   since, and the DB row equal to that logged save (map, x, y);
3. a db_snapshot.py set of the file being written exists first - taken here from `snapshot_label`
   (db_snapshot.py --file <that path>), or named by `snapshot_set` and checked on disk;
4. the row is re-read after the UPDATE and must equal the target.
Only characters.map_name, map_x, map_y, one row, UPDATE only.
"""

import os
import re
import sqlite3
import subprocess
import sys

from . import common
from . import server_logs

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

		The connection takes the exclusive lock first (locking_mode=EXCLUSIVE, BEGIN EXCLUSIVE), then
		re-checks that no other connection holds the file, then updates; nothing can slip in between the
		check and the write. Our own exclusive WAL connection creates a -wal but never a -shm, so the
		re-check looks for the -shm only.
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
				conn.execute("ROLLBACK")
				raise
			return count
		except sqlite3.Error as error:
			raise common.flow_error("sqlite failed on {}: {}".format(os.path.basename(self.path), error))
		finally:
			conn.close()

	def require_unused(self, suffixes=("-wal", "-shm")):
		"""Refuse unless the file is a WAL database (header bytes 18, 19 == 2, so sidecars mean a holder)
		with none of `suffixes` beside it. A rollback-journal file shows no holder, so it cannot be vouched for."""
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


def entered_world_ever(name):
	"""True when the world log holds a 'player entered' record for the character (the whole log, from its start)."""
	whole_log = server_logs.log_watch(common.world_log_path)
	whole_log.offset = 0
	return bool(server_logs.entered_since(whole_log, name))


def logout_proof_around(action, proof_file, name, timeout_s=server_logs.logout_save_wait_s, db_path=None):
	"""Run `action()` (a logout, switch or quit); with `proof_file`, wait for `name`'s logout save in the world
	log and write the proof there (under .claude/scratch/). The log watch is marked BEFORE the action, and the file
	and name are checked before it too, so a bad argument never costs a logout. Returns the action's result
	dict with `logout_proof` added (and `logout_proof_file`)."""
	watch = None
	if proof_file:
		if not name:
			raise common.flow_error("proof_file needs name (the character logging out)")
		common.require_scratch_path(proof_file, "proof file")
		watch = server_logs.log_watch(common.world_log_path)
	result = action()
	if proof_file:
		row = character_row(db_connection(db_path), name)
		if row is None:
			raise common.flow_error("no character {!r} in {}".format(name, player_file))
		if not server_logs.logout_save(watch.records(), row["id"]) and not entered_world_ever(name):
			# a character that never entered the world has no logout save to wait for (and no position to protect)
			result["logout_proof"] = None
			result["logout_proof_skipped"] = "{!r} never entered the world (no 'player entered' in the world log), so " \
			                                 "no logout save exists".format(name)
			return result
		proof = server_logs.wait_logout_saved(watch, row["id"], timeout_s)
		common.write_json_file(proof_file, proof)
		result["logout_proof"] = proof
		result["logout_proof_file"] = proof_file
	return result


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


def write_position(db, ident, name, map_ref, x, y, logout_proof=None, snapshot_label=None, snapshot_set=None,
                   world_watch=None):
	"""Move a logged-out throwaway character. See the module docstring for every guard.

	`world_watch` (a server_logs.log_watch) defaults to one reopened at the proof's offset, so an entry
	after the logout is caught however much later the write happens.
	"""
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
	# 2. logged out, and the logout save is what the row holds
	if not logout_proof or logout_proof.get("character_id") != row["id"]:
		raise common.flow_error("refused: no logout_proof for character {} (server_logs.wait_logout_saved after "
		                        "the logout)".format(row["id"]))
	watch = world_watch
	if watch is None:
		watch = server_logs.log_watch(logout_proof["watch_path"])
		watch.offset = logout_proof["watch_offset"]
	reentered = [record for record, _ in server_logs.entered_since(watch, name)
	             if record["wall_ms"] > logout_proof["commit_wall_ms"]]
	if reentered:
		raise common.flow_error("refused: {!r} entered the world after its logout save: {}".format(
			name, reentered[-1]["line"]))
	current = read_position(db, name)
	logged = (logout_proof["map"], logout_proof["x"], logout_proof["y"])
	if (current["map"], current["x"], current["y"]) != logged:
		raise common.flow_error("refused: the row {} does not equal the logged logout save {}".format(
			(current["map"], current["x"], current["y"]), logged))
	# 3. a snapshot first
	if snapshot_set:
		check_snapshot(snapshot_set, db)
	elif snapshot_label:
		snapshot_set = take_snapshot(snapshot_label, db)
	else:
		raise common.flow_error("refused: pass snapshot_label (a db_snapshot.py set is taken) or snapshot_set")
	# the write
	target_name = map_name(db, map_ref)
	db.update("UPDATE characters SET map_name = ?, map_x = ?, map_y = ? WHERE character_name = ?",
	          (target_name, int(x), int(y), row["id"]))
	# 4. re-read
	after = read_position(db, name)
	if (after["map"], after["x"], after["y"]) != (target_name, int(x), int(y)):
		raise common.flow_error("write did not land: re-read {} after writing {}".format(
			after, (target_name, x, y)))
	return {"before": current, "after": after, "snapshot_set": snapshot_set, "logout_proof": logout_proof["lines"]}
