#!/usr/bin/env python
"""Bot digest: read the bot host's live feeds, dedupe them into patterns, report a short digest.

Commands: collect [--watch N], report [--since-last] [--minutes N], score [--log PATH] [--since HH:MM], ack <id> [--ticket HH-NNNN], ack --list.
Read-only against the bot host (HTTP GET and log reads); writes only under .claude/metrics/bot_digest/.
All console output is ASCII. See README.md next to this file.
"""
import argparse
import csv
import datetime
import glob
import hashlib
import json
import os
import re
import sys
import time
import urllib.request
import zlib

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
OUT_DIR = os.path.join(ROOT, ".claude", "metrics", "bot_digest")
STATE_PATH = os.path.join(OUT_DIR, "state.json")
ACKS_PATH = os.path.join(OUT_DIR, "acks.json")           # ack-owned
REPORT_MARK_PATH = os.path.join(OUT_DIR, "last_report.json")   # report-owned
LOCK_PATH = os.path.join(OUT_DIR, "collect.lock")
PID_PATH = os.path.join(OUT_DIR, "watch.pid")
LOG_DIR = os.path.join(ROOT, "game", "bot_server", "bots", "logs")
REPORT_DIR = os.path.join(ROOT, "game", "bot_server", "bots", "reports")


def set_dirs(out_dir, reports_dir):
	"""Point the state folder and/or the reports folder elsewhere (the --out-dir / --reports-dir test options)."""
	global OUT_DIR, STATE_PATH, ACKS_PATH, REPORT_MARK_PATH, LOCK_PATH, PID_PATH, REPORT_DIR
	if out_dir:
		OUT_DIR = os.path.abspath(out_dir)
		STATE_PATH, ACKS_PATH = os.path.join(OUT_DIR, "state.json"), os.path.join(OUT_DIR, "acks.json")
		REPORT_MARK_PATH, LOCK_PATH, PID_PATH = (os.path.join(OUT_DIR, n) for n in ("last_report.json", "collect.lock", "watch.pid"))
	if reports_dir:
		REPORT_DIR = os.path.abspath(reports_dir)

# (file, how): "own" = every line is new information; "rest" = only lines of channels the own files do not carry
# (bot_host.log repeats the brain and sessions channels; the host's stdout copy, bothost.log, repeats bot_host.log whole
# and is deliberately not read)
LOG_FILES = [
	(os.path.join(LOG_DIR, "bot_brain.log"), "own"),
	(os.path.join(LOG_DIR, "bot_sessions.log"), "own"),
	(os.path.join(LOG_DIR, "bot_network.log"), "own"),
	(os.path.join(LOG_DIR, "bot_host.log"), "rest"),
]
OWN_CHANNELS = ("[brain]", "[sessions]", "[network]")

THOUGHT_URL = os.environ.get("HB_THOUGHT_URL", "http://127.0.0.1:9921")
THOUGHT_KINDS = ("plan", "choice", "target", "spot", "fight", "pvp", "mistake", "escape", "hazard", "errand", "social", "question")

BACKFILL_BYTES = 2 * 1024 * 1024      # first sight of a file: read this much of its tail
BACKFILL_THOUGHTS = 4000              # first sight: start this many thoughts behind the head
MAX_PASS_BYTES =24 * 1024 * 1024     # per file per pass; older bytes are skipped and counted as a gap
BUCKET_KEEP_MIN = 180                 # per-minute history kept
MAX_PATTERNS = 3000
PRUNE_AGE_S = 24 * 3600
PRUNE_COUNT_FLOOR = 5                 # stale patterns at or above this count are kept
RECENT_MAX = 20000                    # cross-source dedupe memory: entries, and
RECENT_WINDOW_S = 45              # how long a message stays matchable against its other-source copy
MAX_EXAMPLES = 2
EXAMPLE_CHARS = 160
MAX_REPORT_FILES = 400
MAX_NAMES = 12
MAX_SERIES_PER_FAMILY = 60
KEY_MAX = 110

LOG_RE = re.compile(r"^\[(\d\d):(\d\d):(\d\d)\.\d+\] \[(DEBUG|LOG|WARN|ERROR)\](?: (\[\w+\]))? ?(.*)$")
THOUGHT_RE = re.compile(r"^\[(\d\d):(\d\d):(\d\d)\.\d+Z \+[\d.]+s\] #(\d+) bot-(\d+)(?: \([^)]*\))? (\w+): (.*)$")
BOT_RE = re.compile(r"^bot-(\d+):? ?(.*)$")
KIND_PREFIX_RE = re.compile(r"^(?:%s): " % "|".join(THOUGHT_KINDS))

LEVEL_RANK = {"LOG": 0, "WARN": 1, "ERROR": 2}
HINT_RULES = [   # (name, weight, regex on the normalized key)
	("REPORT", 4, re.compile(r"report candidate")),
	("DEATH", 4, re.compile(r"\bdied\b|killed by|the death is")),
	("REFUSE", 3, re.compile(r"refused:(?!none)|kept by the server|\brefus(?!ed:)")),
	("FAIL", 3, re.compile(r"\bfailed \(|no path|connection lost")),
	("ESCAPE", 2, re.compile(r"\bescape\b|flees|fled|retreats|runs early")),
	("LEFT", 1, re.compile(r"not worth|leaves ")),
	("IDLE", 1, re.compile(r"\brests?\b|waits for|\bidle\b|no recall scroll|out of mana")),
]

RE_MOB = re.compile(r"\b([a-z][a-z0-9]*(?:_[a-z0-9]+)*) \((\d{4,6})\)")
RE_NPC = re.compile(r"\bnpc\.([a-z0-9_]+)\.name\b")
RE_WORD = re.compile(r"\b([a-z]+(?:_[a-z0-9]+)+)\b")
RE_MAP = re.compile(r"\b(?!at\b|to\b|from\b|by\b|in\b|on\b|of\b)([a-z][a-z0-9]{2,})(?= \(\d+,\d+\))")
RE_SPOT = re.compile(r"\bspot ([a-z][a-z0-9]+) (?=\d+,\d+)")
RE_QUOTED = re.compile(r"'[^']*'")
RE_BRACKET = re.compile(r"\[[^\]]{20,}\]")
RE_PERSON = re.compile(r"(?<=[a-z:,] )[A-Z][a-z]{2,}\b")
RE_NUM = re.compile(r"-?\d+(?:\.\d+)?")
RE_SPACE = re.compile(r"\s+")


def asc(text):
	return str(text).encode("ascii", "replace").decode("ascii")


def now_s():
	return time.time()


def stamp(ts):
	return time.strftime("%H:%M:%S", time.localtime(ts))


def pid_of(key):
	return hashlib.sha1(key.encode("utf-8", "replace")).hexdigest()[:7]


class StateUnreadable(Exception):
	"""A state file exists but could not be read or parsed; callers must not fall back to a fresh state."""


def read_json(path, default):
	"""default only when the file does not exist; any other failure (after retries) raises StateUnreadable."""
	last = None
	for attempt in range(4):
		try:
			with open(path, "r", encoding="utf-8") as handle:
				return json.load(handle)
		except FileNotFoundError:
			return default
		except (ValueError, OSError) as error:
			last = error
			time.sleep(0.25)
	raise StateUnreadable("%s unreadable: %s" % (path, asc(last)))


def write_json(path, data):
	"""Atomic write through a temp file unique to this process."""
	os.makedirs(os.path.dirname(path), exist_ok=True)
	tmp = "%s.%d.tmp" % (path, os.getpid())
	try:
		with open(tmp, "w", encoding="utf-8") as handle:
			json.dump(data, handle, separators=(",", ":"))
		for attempt in range(8):
			try:
				os.replace(tmp, path)
				return
			except OSError:
				time.sleep(0.2)
		raise OSError("could not replace " + path)
	finally:
		if os.path.exists(tmp):
			try:
				os.remove(tmp)
			except OSError:
				pass


# ---------------------------------------------------------------- normalization

def canonical(body):
	"""Strip leading kind labels ("plan: ", "target: ") so a thought and its log copy read the same."""
	for _ in range(3):
		stripped = KIND_PREFIX_RE.sub("", body, count=1)
		if stripped == body:
			break
		body = stripped
	return body


def normalize(body):
	"""Reduce a canonical body to a pattern key plus the names found in it (the separate names dimension)."""
	names = []

	def keep(prefix, token):
		def fn(match):
			names.append(prefix + match.group(1))
			return token
		return fn

	if body.startswith(("walk to ", "door to ")):   # the long step statistics are noise; the refusal reason is the signal
		refused = RE_REFUSED.search(body)
		cut = body.find("; steps sent")
		if cut > 0:
			body = "%s [refused:%s]" % (body[:cut], refused.group(2) if refused and int(refused.group(1)) > 0 else "none")
	text = RE_QUOTED.sub("'<n>'", body)
	text = RE_BRACKET.sub("[...]", text)
	if "picks" in text[:30]:
		cut = re.search(r" over |;", text)
		if cut and cut.start() > 12:
			text = text[:cut.start()]
	text = RE_MOB.sub(keep("mob:", "<mob>(N)"), text)
	text = RE_NPC.sub(keep("mob:", "<mob>"), text)
	text = RE_MAP.sub(keep("map:", "<map>"), text)
	text = RE_SPOT.sub(lambda m: (names.append("map:" + m.group(1)), "spot <map> ")[1], text)
	text = RE_WORD.sub(keep("w:", "<w>"), text)
	text = RE_PERSON.sub("<who>", text)
	text = RE_NUM.sub("N", text)
	text = RE_SPACE.sub(" ", text).strip()
	return text[:KEY_MAX], names


def hints_of(key, level, srcs):
	found = []
	if level == "ERROR":
		found.append(("ERROR", 5))
	elif level == "WARN":
		found.append(("WARN", 3))
	if "question" in srcs:
		found.append(("QUESTION", 3))
	for name, weight, rx in HINT_RULES:
		if rx.search(key):
			found.append((name, weight))
	found.sort(key=lambda item: -item[1])
	return [name for name, _ in found], (found[0][1] if found else 0)


def question_type(key):
	low = key.lower()
	if "two spot options" in low:
		return "spot-tie"
	if "not dead after" in low:
		return "stuck-kill"
	return " ".join(key.split()[:3])


# ---------------------------------------------------------------- counters

RE_ESC_START = re.compile(r"^escape \d+(?:\.\d+)? \(")
RE_ESC_OVER = re.compile(r"^escape over after (\d+) s: ([a-z ]+?)(?: \(|$)")
RE_POTIONS = re.compile(r"(\d+) health potions?")
RE_REFUSED = re.compile(r"refused (\d+) \(([^)]*)\)")
RE_LEAVES = re.compile(r"leaves ([a-z0-9_]+) x(\d+)")
RE_PICKS = re.compile(r"picks up ([a-z0-9_]+) x(\d+)")
RE_SOLD = re.compile(r"sold (\d+) items for (\d+) gold")
RE_REPAIRED = re.compile(r"repaired (\d+)")
RE_BOUGHT = re.compile(r"bought (\d+) for")
RE_KILLED = re.compile(r"^killed ([a-z0-9_]+) \(\d+\)")
RE_KILLEDBY = re.compile(r"killed by npc\.([a-z0-9_]+)\.name")
RE_CAND = re.compile(r"report candidate: ([a-z0-9_]+)")
RE_WALKFAIL = re.compile(r"walk to .*: failed \(([a-z ]+?)(?: from| after|\))")


def count_events(body, level, add):
	"""Roll one canonical message up into named counters: add(name, amount)."""
	if "killed" in body:
		match = RE_KILLEDBY.search(body)
		if match:
			add("deaths", 1)
			add("deaths:" + match.group(1), 1)
		match = RE_KILLED.match(body)
		if match:
			add("kills", 1)
			add("kills:" + match.group(1), 1)
	if body.startswith("escape "):
		if RE_ESC_START.match(body):
			add("escapes", 1)
			potions = RE_POTIONS.search(body)
			if potions is None:
				add("escapes:potions_unknown", 1)
			else:
				add("escapes:with_potions" if int(potions.group(1)) > 0 else "escapes:no_potions", 1)
		match = RE_ESC_OVER.match(body)
		if match:
			add("escape_over:" + match.group(2).strip().replace(" ", "_"), 1)
			if match.group(2).strip().startswith("rested"):
				add("rest_secs", int(match.group(1)))
	if body.startswith("rests on"):
		add("rests", 1)
	if "out of mana at" in body:
		add("mana_waits", 1)
	if "recall scroll" in body:
		if "kept by the server" in body:
			add("recall_refusals:kept_by_server", 1)
		if body.startswith("no recall scroll"):
			add("recall_refusals:none_owned", 1)
	if "refused" in body:
		match = RE_REFUSED.search(body)
		if match and int(match.group(1)) > 0:
			add("refusals:" + match.group(2).strip().replace(" ", "_"), int(match.group(1)))
	if body.startswith("leaves "):
		match = RE_LEAVES.match(body)
		if match:
			add("left", 1)
			add("left:" + match.group(1), 1)
	if body.startswith("picks up "):
		match = RE_PICKS.match(body)
		if match:
			add("pickups", 1)
			add("pickups:" + match.group(1), 1)
	if "errand done" in body:
		for rx, name in ((RE_SOLD, "sold"), (RE_REPAIRED, "repairs"), (RE_BOUGHT, "bought")):
			match = rx.search(body)
			if match and int(match.group(1)) > 0:
				add(name, int(match.group(1)))
				if name == "sold":
					add("sold_gold", int(match.group(2)))
	if "report candidate" in body:
		match = RE_CAND.search(body)
		if match:
			add("report_candidates", 1)
			add("report_candidates:" + match.group(1), 1)
	if "failed (" in body and body.startswith("walk to"):
		match = RE_WALKFAIL.search(body)
		add("walk_fail:" + (match.group(1).strip().replace(" ", "_") if match else "other"), 1)
	if body.startswith("poisoned at"):
		add("poisoned", 1)
	elif body.startswith("poison cured"):
		add("poison_cured", 1)
	elif body.startswith("no usable weapon"):
		add("no_weapon", 1)
	elif "game connection lost" in body:
		add("connection_lost", 1)


# ---------------------------------------------------------------- state

def empty_state():
	return {"v": 2, "reports": {}, "thought_cursor": None, "files": {}, "patterns": {}, "series": {}, "recent": {}, "stats": {}, "population": None,
		"bots_online": None, "saved": 0, "first_collect": now_s()}


class Collector:
	def __init__(self, state):
		self.state = state
		self.now = now_s()
		local = datetime.datetime.fromtimestamp(self.now)
		self.mid_local = local.replace(hour=0, minute=0, second=0, microsecond=0).timestamp()
		self.mid_utc = (int(self.now) // 86400) * 86400
		self.pid_cache = {}
		self.pass_stats = {"thoughts": 0, "log_lines": 0, "debug_skipped": 0, "dup": 0, "new_patterns": 0, "gap_bytes": 0}

	def event_ts(self, h, m, s, utc):
		ts = (self.mid_utc if utc else self.mid_local) + int(h) * 3600 + int(m) * 60 + int(s)
		return ts - 86400 if ts > self.now + 120 else ts

	def add_series(self, name, amount, minute):
		series = self.state["series"]
		entry = series.get(name)
		if entry is None:
			family = name.split(":", 1)[0]
			if ":" in name and sum(1 for k in series if k.startswith(family + ":")) >= MAX_SERIES_PER_FAMILY:
				name = family + ":other"
				entry = series.get(name)
			if entry is None:
				entry = series[name] = {"n": 0, "b": {}}
		entry["n"] += amount
		entry["b"][str(minute)] = entry["b"].get(str(minute), 0) + amount

	def ingest(self, source, level, ts, bot, raw_body, src_tag, example=None):
		"""Count one message. source is "thought" or "log"; a thought and its log copy are counted once.

		recent maps a message hash to [source, pending, ingest time]: pending copies from one source still waiting for the
		other source's copy, so 3 thoughts and their 3 log copies count 3."""
		body = canonical(raw_body)
		key, names = normalize(body)
		if not key:
			return
		pid = self.pid_cache.get(key)
		if pid is None:
			pid = self.pid_cache[key] = pid_of(key)
		patterns = self.state["patterns"]
		pat = patterns.get(pid)
		minute = int(ts // 60)
		recent = self.state["recent"]
		dedupe = "%08x" % zlib.crc32(("%s|%s" % (bot, body)).encode("utf-8", "replace"))
		prior = recent.get(dedupe)
		duplicate = prior is not None and prior[0] != source and prior[1] > 0
		if duplicate:
			prior[1] -= 1
			prior[2] = int(self.now)
			self.pass_stats["dup"] += 1
		elif prior is not None and prior[0] == source:
			prior[1] += 1
			prior[2] = int(self.now)
		else:
			recent[dedupe] = [source, 1, int(self.now)]
		if pat is None:
			pat = patterns[pid] = {"key": key, "n": 0, "first": ts, "seen": self.now, "last": ts, "bots": 0, "ex": [], "names": {},
				"b": {}, "src": [], "lvl": "LOG"}
			self.pass_stats["new_patterns"] += 1
		if src_tag not in pat["src"]:
			pat["src"].append(src_tag)
		if LEVEL_RANK.get(level, 0) > LEVEL_RANK[pat["lvl"]]:
			pat["lvl"] = level
		if duplicate:
			return
		pat["n"] += 1
		pat["first"] = min(pat["first"], ts)
		pat["last"] = max(pat["last"], ts)
		if bot is not None and 0 <= bot < 4096:
			pat["bots"] = int(pat["bots"]) | (1 << bot)
		pat["b"][str(minute)] = pat["b"].get(str(minute), 0) + 1
		if len(pat["ex"]) >= MAX_EXAMPLES:
			pat["ex"].pop(0)
		pat["ex"].append([int(ts), bot, (example or body)[:EXAMPLE_CHARS]])
		pnames = pat["names"]
		for name in names:
			if name in pnames or len(pnames) < MAX_NAMES:
				pnames[name] = pnames.get(name, 0) + 1
		count_events(body, level, lambda name, amount: self.add_series(name, amount, minute))

	# ---- thoughts

	def collect_thoughts(self):
		state = self.state
		stats = state["stats"]
		deadline = time.time() + 25
		total = 0
		for _ in range(60):
			cursor = state["thought_cursor"]
			fresh = cursor is None
			if fresh:   # first sight (or a host restart): start a short way behind the head
				try:
					with urllib.request.urlopen(THOUGHT_URL + "/thoughts?limit=1", timeout=8) as reply:
						head_line = reply.read().decode("utf-8", "replace").strip().split("\n")[-1]
					cursor = state["thought_cursor"] = max(0, int(head_line.split(": ")[1]) - BACKFILL_THOUGHTS)
				except Exception as error:
					stats["thought_error"] = asc(error)[:120]
					return total
			target = "/thoughts?since=%d&limit=1000" % cursor
			try:
				with urllib.request.urlopen(THOUGHT_URL + target, timeout=8) as reply:
					text = reply.read().decode("utf-8", "replace")
			except Exception as error:
				stats["thought_error"] = asc(error)[:120]
				return total
			stats.pop("thought_error", None)
			more = False
			head = None
			lines = 0
			for line in text.split("\n"):
				if line.startswith("cursor: "):
					head = int(line[8:])
					continue
				if line.startswith("(") and "more matching not shown" in line:
					more = True
					continue
				match = THOUGHT_RE.match(line)
				if not match:
					continue
				lines += 1
				h, m, s, seq, bot, kind, body = match.groups()
				if lines == 1 and not fresh and int(seq) > cursor + 1:   # the ring dropped entries before we asked
					stats["thought_gap"] = stats.get("thought_gap", 0) + int(seq) - cursor - 1
				ts = self.event_ts(h, m, s, True)
				self.ingest("thought", "LOG", ts, int(bot), body, kind)
			total += lines
			if head is None:
				return total
			if cursor is not None and head < cursor:
				stats["thought_resets"] = stats.get("thought_resets", 0) + 1
				stats["thought_reset_at"] = int(self.now)
				state["thought_cursor"] = None
				continue
			state["thought_cursor"] = head
			if not more or lines == 0 or time.time() > deadline:
				break
		return total

	def collect_bots(self):
		try:
			with urllib.request.urlopen(THOUGHT_URL + "/bots", timeout=8) as reply:
				tail = reply.read().decode("utf-8", "replace").strip().split("\n")[-1]
			match = re.match(r"(\d+) online", tail)
			self.state["bots_online"] = int(match.group(1)) if match else None
		except Exception:
			self.state["bots_online"] = None

	# ---- files

	def read_new_bytes(self, path, backfill):
		"""Return the whole lines added to path since the stored offset; a truncated or replaced file restarts from its top."""
		files = self.state["files"]
		stats = self.state["stats"]
		try:
			size = os.path.getsize(path)
		except OSError:
			return ""
		with open(path, "rb") as handle:
			entry = files.get(path)
			skip_partial = False
			if entry is None:
				offset = max(0, size - backfill)
				skip_partial = offset > 0
			else:
				offset = entry["off"]
				seen = handle.read(entry["hlen"])
				if size < offset or hashlib.sha1(seen).hexdigest() != entry["head"]:
					offset = 0
					stats["file_resets"] = stats.get("file_resets", 0) + 1
			if size - offset > MAX_PASS_BYTES:
				self.pass_stats["gap_bytes"] += size - offset - MAX_PASS_BYTES
				offset = size - MAX_PASS_BYTES
				skip_partial = True
			handle.seek(0)
			hlen = min(256, size)
			head = hashlib.sha1(handle.read(hlen)).hexdigest()
			handle.seek(offset)
			data = handle.read(size - offset)
		if skip_partial:
			cut = data.find(b"\n")
			offset += cut + 1 if cut >= 0 else len(data)
			data = data[cut + 1:] if cut >= 0 else b""
		end = data.rfind(b"\n")
		if end < 0:
			files[path] = {"off": offset, "head": head, "hlen": hlen}
			return ""
		files[path] = {"off": offset + end + 1, "head": head, "hlen": hlen}
		return data[:end].decode("utf-8", "replace").replace("\r", "")

	def collect_log(self, path, how):
		text = self.read_new_bytes(path, BACKFILL_BYTES)
		if not text:
			return 0
		tag = {"[brain]": "brain", "[sessions]": "sessions", "[network]": "network"}
		count = 0
		for line in text.split("\n"):
			if " [DEBUG]" in line[:26]:
				self.pass_stats["debug_skipped"] += 1
				continue
			if how == "rest" and any(c in line[:44] for c in OWN_CHANNELS):
				continue
			match = LOG_RE.match(line)
			if not match:
				continue
			h, m, s, level, channel, msg = match.groups()
			ts = self.event_ts(h, m, s, False)
			bot = None
			botmatch = BOT_RE.match(msg)
			if botmatch:
				bot = int(botmatch.group(1))
				msg = botmatch.group(2)
			self.ingest("log", level, ts, bot, msg, tag.get(channel, "host"))
			count += 1
		self.pass_stats["log_lines"] += count
		return count

	def collect_reports(self):
		"""Each top-level *.json in reports/ is ONE rewritten-in-place report object (never an appended log), keyed by its file
		name. A new file is a NEW report; a rising `count` is a delta in the window. The `.writing/` subfolder is skipped
		(only top-level files are listed) and a file that does not parse is retried next pass."""
		known = self.state.setdefault("reports", {})
		for stale in [n for n, v in known.items() if not isinstance(v, dict) or "sig" not in v]:
			del known[stale]   # entries from the earlier per-file layout
		if not os.path.isdir(REPORT_DIR):
			known.clear()
			return
		names = [n for n in os.listdir(REPORT_DIR) if n.endswith(".json") and os.path.isfile(os.path.join(REPORT_DIR, n))]
		names = sorted(names, key=lambda n: -os.path.getmtime(os.path.join(REPORT_DIR, n)))[:MAX_REPORT_FILES]
		minute = int(self.now // 60)
		for name in names:
			path = os.path.join(REPORT_DIR, name)
			try:
				info = os.stat(path)
				sig = [info.st_mtime_ns, info.st_size]
				rec = known.get(name)
				if rec and rec["sig"] == sig:
					continue
				with open(path, "r", encoding="utf-8") as handle:
					data = json.load(handle)
			except (OSError, ValueError):
				continue   # missing, mid-rewrite or not JSON yet: retry next pass
			if not isinstance(data, dict):
				continue
			count = data.get("count")
			count = int(count) if isinstance(count, (int, float)) else len(data.get("examples") or []) or 1
			if rec is None:
				rec = known[name] = {"first": self.now, "count": 0, "b": {}}
			delta = count - rec["count"] if count >= rec["count"] else count   # a smaller count is a restarted tally
			bots = data.get("bots")
			rec.update({"sig": sig, "count": count, "last": self.now,
				"kind": re.sub(r"[^a-z0-9]+", "-", str(data.get("kind") or name.split("-")[0]).lower())[:40] or "report",
				"topic": RE_SPACE.sub(" ", str(data.get("topic") or ""))[:60], "fact": RE_SPACE.sub(" ", str(data.get("fact") or ""))[:200],
				"bot_count": int(data["bot_count"]) if isinstance(data.get("bot_count"), (int, float)) else (len(bots) if isinstance(bots, list) else 0)})
			if delta > 0:
				rec["b"][str(minute)] = rec["b"].get(str(minute), 0) + delta
				self.add_series("reports:" + rec["kind"], delta, minute)
		live = set(names)
		for name in [n for n in known if n not in live]:
			del known[name]

	def collect_population(self):
		files = glob.glob(os.path.join(LOG_DIR, "population_*.csv"))
		if not files:
			return
		newest = max(files, key=os.path.getmtime)
		try:
			with open(newest, "r", encoding="utf-8", newline="") as handle:
				rows = list(csv.DictReader(handle))
			if rows:
				self.state["population"] = {"file": os.path.basename(newest), "row": rows[-1]}
		except OSError:
			pass

	def prune(self):
		state = self.state
		patterns = state["patterns"]
		cutoff_min = int(self.now // 60) - BUCKET_KEEP_MIN
		for pat in patterns.values():
			pat["b"] = {m: n for m, n in pat["b"].items() if int(m) >= cutoff_min}
		for name in list(state["series"]):
			entry = state["series"][name]
			entry["b"] = {m: n for m, n in entry["b"].items() if int(m) >= cutoff_min}
		for rec in state.get("reports", {}).values():
			rec["b"] = {m: n for m, n in rec["b"].items() if int(m) >= cutoff_min}
		recent = state["recent"]
		for old in [k for k, v in recent.items() if self.now - v[2] > RECENT_WINDOW_S]:
			del recent[old]
		files = state["files"]
		for path in [p for p in files if not os.path.exists(p)]:
			del files[path]
		for old in list(recent)[: max(0, len(recent) - RECENT_MAX)]:
			del recent[old]
		for pid in [p for p, v in patterns.items() if self.now - v["last"] > PRUNE_AGE_S and v["n"] < PRUNE_COUNT_FLOOR]:
			del patterns[pid]
		if len(patterns) > MAX_PATTERNS:
			ranked = sorted(patterns, key=lambda p: (patterns[p]["last"], patterns[p]["n"]))
			for pid in ranked[: len(patterns) - MAX_PATTERNS]:
				del patterns[pid]


def pack_state(state):
	"""bots masks go to hex for JSON; unpack_state reverses."""
	out = dict(state)
	out["patterns"] = {pid: dict(p, bots="%x" % int(p["bots"])) for pid, p in state["patterns"].items()}
	return out


def unpack_state(state):
	for pat in state["patterns"].values():
		if isinstance(pat["bots"], str):
			pat["bots"] = int(pat["bots"] or "0", 16)
	return state


def load_state():
	state = read_json(STATE_PATH, None)
	if not state or state.get("v") != 2:   # absent, or from before the recent/seen layout: start clean
		return empty_state()
	return unpack_state(state)


def pid_alive(pid):
	"""Whether a process with this id exists (read-only probe; never signals the process)."""
	if os.name == "nt":
		import ctypes
		handle = ctypes.windll.kernel32.OpenProcess(0x1000, False, pid)   # PROCESS_QUERY_LIMITED_INFORMATION
		if not handle:
			return False
		ctypes.windll.kernel32.CloseHandle(handle)
		return True
	return os.path.exists("/proc/%d" % pid)


def lock_acquire(interval):
	os.makedirs(OUT_DIR, exist_ok=True)
	stale = max(180, interval * 4)
	holder = "?"
	for attempt in range(2):
		try:
			fd = os.open(LOCK_PATH, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
		except FileExistsError:
			try:
				with open(LOCK_PATH, "r", encoding="ascii", errors="replace") as handle:
					holder = handle.read().strip()
				holder_pid = int(holder.split()[1])
				if pid_alive(holder_pid) and now_s() - os.path.getmtime(LOCK_PATH) < stale:
					return False, holder
			except (OSError, ValueError, IndexError):
				pass   # unreadable or malformed: treat as stale
			try:
				os.remove(LOCK_PATH)   # stale: clear it and retry the exclusive create
			except OSError:
				return False, holder
			continue
		with os.fdopen(fd, "w", encoding="ascii") as handle:
			handle.write("pid %d" % os.getpid())
		return True, ""
	return False, holder


def lock_release():
	try:
		os.remove(LOCK_PATH)
	except OSError:
		pass


def collect_once():
	started = time.time()
	state = load_state()
	collector = Collector(state)
	timings = {}

	stats = state["stats"]
	errors = {}

	def timed(name, fn, *args):
		"""Run one stage; a failure is recorded and the other stages and the save still happen."""
		t0 = time.time()
		result = 0
		try:
			result = fn(*args)
		except Exception as error:
			errors[name] = "%s: %s" % (type(error).__name__, asc(error)[:100])
		timings[name] = time.time() - t0
		return result

	thoughts = timed("thoughts", collector.collect_thoughts)
	timed("bots", collector.collect_bots)
	for path, how in LOG_FILES:
		if os.path.exists(path):
			timed(os.path.basename(path), collector.collect_log, path, how)
	timed("reports", collector.collect_reports)
	timed("population", collector.collect_population)
	timed("prune", collector.prune)
	stats["stage_errors"] = errors
	state["saved"] = now_s()
	stats["passes"] = stats.get("passes", 0) + 1
	stats["last_pass"] = dict(collector.pass_stats, seconds=round(time.time() - started, 2))
	stats["gap_total"] = stats.get("gap_total", 0) + collector.pass_stats["gap_bytes"]
	t0 = time.time()
	write_json(STATE_PATH, pack_state(state))
	timings["save"] = time.time() - t0
	total = time.time() - started
	ps = collector.pass_stats
	return ("collect: %.2fs (save %.2fs) thoughts=%d log_lines=%d debug_skipped=%d dup=%d new_patterns=%d patterns=%d%s" % (
		total, timings["save"], thoughts, ps["log_lines"], ps["debug_skipped"], ps["dup"], ps["new_patterns"],
		len(state["patterns"]), (" GAP=%dKB" % (ps["gap_bytes"] // 1024)) if ps["gap_bytes"] else "")
		+ ("  thought_error=" + stats["thought_error"] if "thought_error" in stats else "")
		+ ("  STAGE_ERRORS=%s" % errors if errors else ""), timings)


def cmd_collect(args):
	interval = args.watch or 0
	got, holder = lock_acquire(interval or 60)
	if not got:
		print(asc("collect: another collector holds %s (%s); not running" % (LOCK_PATH, holder)))
		return 1
	try:
		if not interval:
			try:
				print(asc(collect_once()[0]))
			except StateUnreadable as error:
				print(asc("collect: skipped, state unreadable (%s); nothing was overwritten" % error))
				return 1
			return 0
		with open(PID_PATH, "w", encoding="ascii") as handle:
			handle.write(str(os.getpid()))
		print("watch: pid %d, every %d s (stop by PID)" % (os.getpid(), interval))
		sys.stdout.flush()
		passes = 0
		while True:
			t0 = time.time()
			try:
				line, _ = collect_once()
			except Exception as error:
				line = "collect failed: %s" % asc(error)
			print("[%s] %s" % (stamp(time.time()), asc(line)))
			sys.stdout.flush()
			os.utime(LOCK_PATH, None)
			passes += 1
			if args.passes and passes >= args.passes:
				break
			time.sleep(max(0.5, interval - (time.time() - t0)))
		return 0
	except KeyboardInterrupt:
		return 0
	finally:
		lock_release()
		if interval:
			try:
				os.remove(PID_PATH)
			except OSError:
				pass


# ---------------------------------------------------------------- report

def window_sum(buckets, lo, hi):
	return sum(n for m, n in buckets.items() if lo <= int(m) < hi)


def popcount(value):
	return bin(int(value)).count("1")


def clip(text, width):
	text = asc(text)
	return text if len(text) <= width else text[: width - 3] + "..."


def fmt_delta(cur, prev):
	if prev == 0:
		return "%d (prev 0)" % cur
	return "%d (prev %d, %+d)" % (cur, prev, cur - prev)


def build_report(state, acks, last_report, window_min, since_last, limits):
	now = now_s()
	hi = int(now // 60) + 1
	lo = hi - window_min
	plo = lo - window_min
	patterns = state["patterns"]
	series = state["series"]
	width = limits["width"]
	new_since = last_report if (since_last and last_report) else now - window_min * 60
	out = []

	age = now - state.get("saved", 0)
	pop = state.get("population")
	row = pop["row"] if pop else {}
	out.append("BOT DIGEST %s  window=%d min (prev window %d min)  collected %s ago  patterns=%d  bots_online=%s" % (
		time.strftime("%Y-%m-%d %H:%M:%S"), window_min, window_min, "%ds" % age if age < 3600 else "%.1fh" % (age / 3600),
		len(patterns), state.get("bots_online")))
	if pop:
		out.append("population (%s): in_game=%s online=%s deaths=%s failures=%s logins=%s" % (
			pop["file"], row.get("in_game"), row.get("online"), row.get("deaths"), row.get("failures"), row.get("logins")))
	stats = state.get("stats", {})
	notes = []
	if age > 300:
		notes.append("STALE: collector has not run for %ds" % age)
	if stats.get("thought_error"):
		notes.append("thought stream: " + stats["thought_error"])
	if stats.get("gap_total"):
		notes.append("log gap skipped %d KB total" % (stats["gap_total"] // 1024))
	if stats.get("thought_resets"):
		notes.append("thought cursor reset %dx (host restart, last %s)" % (stats["thought_resets"], stamp(stats["thought_reset_at"])))
	if stats.get("thought_gap"):
		notes.append("%d thoughts lost to the ring between passes" % stats["thought_gap"])
	for stage, error in stats.get("stage_errors", {}).items():
		notes.append("stage %s failed: %s" % (stage, error))
	if stats.get("file_resets"):
		notes.append("log files reset %dx" % stats["file_resets"])
	if not last_report:
		notes.append("first report: everything counts as new (baseline)")
	for note in notes:
		out.append("note: " + note)

	def info(pid, pat):
		ack = acks.get(pid)
		cur = window_sum(pat["b"], lo, hi)
		prev = window_sum(pat["b"], plo, lo)
		hints, weight = hints_of(pat["key"], pat["lvl"], pat["src"])
		return {"pid": pid, "pat": pat, "cur": cur, "prev": prev, "hints": hints, "weight": weight, "ack": ack}

	def line_for(item, with_example=False):
		pat = item["pat"]
		mark = ""
		if item["ack"]:
			mark = " ACK" + ("(%s)" % item["ack"]["ticket"] if item["ack"].get("ticket") else "")
		text = "  %s w=%d prev=%d tot=%d bots=%d [%s]%s %s" % (item["pid"], item["cur"], item["prev"], pat["n"], popcount(pat["bots"]),
			",".join(item["hints"]) or "-", mark, pat["key"])
		lines = [clip(text, width)]
		if with_example and pat["ex"]:
			ts, bot, body = pat["ex"][-1]
			lines.append(clip("      e: %s bot-%s %s" % (stamp(ts), "%06d" % bot if bot is not None else "-", body), width))
		return lines

	items = [info(pid, pat) for pid, pat in patterns.items()]
	active = [i for i in items if i["cur"] > 0]

	# rolled-up counters
	out.append("")
	out.append("== COUNTERS (window vs previous window) ==")
	families = {}
	for name, entry in series.items():
		cur = window_sum(entry["b"], lo, hi)
		prev = window_sum(entry["b"], plo, lo)
		if cur or prev:
			family, _, sub = name.partition(":")
			families.setdefault(family, {})[sub] = (cur, prev)
	order = ["deaths", "escapes", "escape_over", "rests", "rest_secs", "mana_waits", "refusals", "recall_refusals", "left", "pickups",
		"sold", "sold_gold", "bought", "repairs", "kills", "report_candidates", "walk_fail", "poisoned", "poison_cured", "no_weapon",
		"connection_lost"]
	order += [f for f in sorted(families) if f not in order]
	shown = 0
	for family in order:
		if family not in families or shown >= limits["families"]:
			continue
		subs = families[family]
		total = subs.get("", (0, 0))
		named = sorted(((k, v) for k, v in subs.items() if k), key=lambda kv: -kv[1][0])
		if not total[0] and not total[1] and named:
			total = (sum(v[0] for _, v in named), sum(v[1] for _, v in named))
		text = "  %-17s %s" % (family, fmt_delta(*total))
		if named:
			text += ": " + ", ".join("%s %d(%d)" % (k, v[0], v[1]) for k, v in named[: limits["names"]])
		out.append(clip(text, width))
		shown += 1
	if not shown:
		out.append("  (no counter activity in the window)")

	# new patterns
	new = sorted((i for i in items if i["pat"].get("seen", i["pat"]["first"]) >= new_since and not i["ack"]), key=lambda i: (-i["weight"], -i["pat"]["n"]))
	out.append("")
	out.append("== NEW patterns since %s (not acknowledged): %d ==" % (stamp(new_since), len(new)))
	for item in new[: limits["new"]]:
		out.extend(line_for(item, True))
	if len(new) > limits["new"]:
		out.append("  ... %d more (see the digest file)" % (len(new) - limits["new"]))

	# rising
	rising = [i for i in active if i["pat"].get("seen", i["pat"]["first"]) < new_since and i["cur"] >= 20 and i["cur"] >= 3 * max(i["prev"], 1) and not i["ack"]]
	rising.sort(key=lambda i: -(i["cur"] / max(i["prev"], 1)))
	out.append("")
	out.append("== RISING (window >= 3x previous, >= 20 events, not acknowledged): %d ==" % len(rising))
	for item in rising[: limits["rising"]]:
		out.extend(line_for(item))

	# bot host report files, grouped by kind
	reports = state.get("reports", {})
	kinds = {}
	for name, rec in reports.items():
		cur = window_sum(rec["b"], lo, hi)
		prev = window_sum(rec["b"], plo, lo)
		entry = kinds.setdefault(rec["kind"], {"files": 0, "cur": 0, "prev": 0, "total": 0, "new": 0})
		entry["files"] += 1
		entry["cur"] += cur
		entry["prev"] += prev
		entry["total"] += rec["count"]
		entry["new"] += rec["first"] >= new_since
	out.append("")
	out.append("== BOT REPORTS (host report files): %d files, %d kinds ==" % (len(reports), len(kinds)))
	for kind, entry in sorted(kinds.items(), key=lambda kv: (-kv[1]["cur"], -kv[1]["total"]))[: limits["kinds"]]:
		out.append(clip("  %-22s files=%d new=%d window +%d (prev +%d) total=%d" % (kind, entry["files"], entry["new"], entry["cur"],
			entry["prev"], entry["total"]), width))
	fresh = sorted(((n, r) for n, r in reports.items() if r["first"] >= new_since), key=lambda nr: -nr[1]["count"])
	for name, rec in fresh[: limits["new_reports"]]:
		out.append(clip("  NEW %s | %s | %s | count=%d bots=%d" % (rec["kind"], rec["topic"], rec["fact"], rec["count"], rec["bot_count"]), width))
	if len(fresh) > limits["new_reports"]:
		out.append("  ... %d more new reports (see the digest file)" % (len(fresh) - limits["new_reports"]))
	risers = sorted(((window_sum(r["b"], lo, hi), n, r) for n, r in reports.items() if r["first"] < new_since), key=lambda t: -t[0])
	for cur, name, rec in [t for t in risers if t[0] > 0][: limits["rep_files"]]:
		out.append(clip("  +%d %s | %s | %s | total=%d bots=%d" % (cur, rec["kind"], rec["topic"], rec["fact"], rec["count"], rec["bot_count"]), width))

	# report candidates
	cands = sorted((i for i in active if "REPORT" in i["hints"]), key=lambda i: -i["cur"])
	out.append("")
	out.append("== REPORT CANDIDATES in window: %d patterns ==" % len(cands))
	for item in cands[: limits["cands"]]:
		out.extend(line_for(item, True))

	# questions
	qtypes = {}
	for item in items:
		if "question" in item["pat"]["src"] and (item["cur"] or item["prev"]):
			qt = question_type(item["pat"]["key"])
			cur, prev, ids = qtypes.get(qt, (0, 0, []))
			qtypes[qt] = (cur + item["cur"], prev + item["prev"], ids + [item["pid"]])
	out.append("")
	out.append("== QUESTIONS by type ==")
	for qt, (cur, prev, ids) in sorted(qtypes.items(), key=lambda kv: -kv[1][0])[: limits["questions"]]:
		ackd = sum(1 for p in ids if p in acks)
		out.append(clip("  %-28s %s  patterns=%d (%d ack) e.g. %s" % (clip(qt, 28), fmt_delta(cur, prev), len(ids), ackd, ids[0]), width))
	if not qtypes:
		out.append("  (none)")

	# flagged and top
	flagged = sorted((i for i in active if i["weight"] > 0 and i["pid"] not in {n["pid"] for n in new}),
		key=lambda i: (-i["weight"], -i["cur"]))
	out.append("")
	out.append("== TOP FLAGGED (severity hint, in window; acked marked) ==")
	for item in flagged[: limits["flagged"]]:
		out.extend(line_for(item))
	top = sorted(active, key=lambda i: -i["cur"])
	out.append("")
	out.append("== TOP BY COUNT in window ==")
	for item in top[: limits["top"]]:
		out.extend(line_for(item))
	out.append("")
	out.append("ack a pattern: python .claude/tools/bot_digest/digest.py ack <id> [--ticket HH-NNNN]")
	return out


COMPACT = {"width": 140, "families": 10, "names": 4, "new": 4, "rising": 3, "cands": 3, "questions": 4, "flagged": 5, "top": 5,
	"kinds": 6, "new_reports": 4, "rep_files": 3}
FULL = {"width": 200, "families": 40, "names": 12, "new": 60, "rising": 30, "cands": 25, "questions": 25, "flagged": 40, "top": 40,
	"kinds": 40, "new_reports": 60, "rep_files": 40}


def cmd_report(args):
	try:
		state = load_state()
		acks = read_json(ACKS_PATH, {})
		last = read_json(REPORT_MARK_PATH, {}).get("last_report")
	except StateUnreadable as error:
		print(asc("report: %s; not reporting" % error))
		return 1
	if not state["patterns"] and not state["series"]:
		print("report: no collected data yet; run collect first")
		return 1
	window = args.minutes
	if args.since_last and last:
		window = int(min(BUCKET_KEEP_MIN // 2, max(1, round((now_s() - last) / 60))))
	window = max(1, min(BUCKET_KEEP_MIN // 2, window))
	compact = build_report(state, acks, last, window, args.since_last, COMPACT)
	full = build_report(state, acks, last, window, args.since_last, FULL)
	os.makedirs(OUT_DIR, exist_ok=True)
	path = os.path.join(OUT_DIR, "digest_%s.md" % time.strftime("%Y%m%d_%H%M%S"))
	with open(path, "w", encoding="utf-8") as handle:
		handle.write("```\n" + "\n".join(asc(x) for x in full) + "\n```\n")
	old = sorted(glob.glob(os.path.join(OUT_DIR, "digest_*.md")))
	for stale in old[:-100]:
		os.remove(stale)
	write_json(REPORT_MARK_PATH, {"last_report": now_s()})
	print("\n".join(asc(x) for x in compact))
	print(asc("(%d lines; full digest: %s)" % (len(compact), path)))
	return 0


def cmd_ack(args):
	try:
		acks = read_json(ACKS_PATH, {})
	except StateUnreadable as error:
		print(asc("ack: %s; not changing acks" % error))
		return 1
	if args.list:
		for pid, ack in sorted(acks.items(), key=lambda kv: kv[1]["ts"]):
			print("%s %s %s %s" % (pid, ack.get("ticket") or "-", time.strftime("%Y-%m-%d", time.localtime(ack["ts"])), clip(ack["key"], 110)))
		print("%d acknowledged" % len(acks))
		return 0
	if not args.pattern:
		print("ack: give a pattern id (or --list)")
		return 2
	if args.remove:
		hit = [p for p in acks if p.startswith(args.pattern)]
		for pid in hit:
			del acks[pid]
		write_json(ACKS_PATH, acks)
		print("ack: removed %d" % len(hit))
		return 0
	try:
		state = load_state()
	except StateUnreadable as error:
		print(asc("ack: %s" % error))
		return 1
	hit = [p for p in state["patterns"] if p.startswith(args.pattern)]
	if len(hit) != 1:
		print("ack: %d patterns match '%s'%s" % (len(hit), args.pattern, "" if hit else " (pattern may have been pruned)"))
		return 1
	pid = hit[0]
	acks[pid] = {"ticket": args.ticket, "ts": now_s(), "key": state["patterns"][pid]["key"]}
	write_json(ACKS_PATH, acks)
	print(asc("ack: %s %s%s" % (pid, clip(state["patterns"][pid]["key"], 100), " -> " + args.ticket if args.ticket else "")))
	return 0


# ---------------------------------------------------------------------------------------------------------------
# score: the bot intelligence scorecard (HH-0787). Reads one bot host stdout log, prints measured components and a
# 0-10 score. The score is a weighted sum of component scores, each 0-10; every constant below is tunable.
#
# Calibration (2026-12-09): the run in .claude/scratch/pm/side/bothost.log (07:23-08:32, ~400 bots) was judged "about
# 6" by hand; with the honest measures (escape judged by its own over-line, exp per bot-hour) it scores 5.6, and the
# score is not forced to 6. Half that run's death rate (5.6) with a 95% escape rate scores 7.8, about 8.
# ---------------------------------------------------------------------------------------------------------------
SCORE_WEIGHT_DEATHS = 0.45     # survival is the main sign of intelligence: deaths per 100 bot-hours
SCORE_WEIGHT_ESCAPE = 0.35     # when in trouble, does the bot get out alive
SCORE_WEIGHT_EXP = 0.20        # does it still earn: visit exp per BOT-hour vs a per-band target (a bot that hides or idles lowers it)
DEATHS_BEST = 0.0              # deaths per 100 bot-hours that earns 10/10
DEATHS_WORST = 18.5            # deaths per 100 bot-hours that earns 0/10 (linear between)
ESCAPE_BEST = 1.0              # escape success rate that earns 10/10
ESCAPE_WORST = 0.5             # escape success rate that earns 0/10 (linear between)
ESCAPE_WINDOW_S = 30           # episode merge window, and the fallback death window when an escape has no over-line
EXP_TARGET_BY_BAND = {0: 2000, 1: 4000, 2: 8600, 3: 11400, 4: 14800, 5: 21500, 6: 26000, 7: 26000, 8: 26000, 9: 26000}   # exp per bot-hour (idle hours included); ~1.3x the 2026-12-09 run
EXP_RATIO_FULL = 1.0           # exp/h at EXP_RATIO_FULL x target earns 10/10 (linear from 0)
SCORE_MIN_BOT_HOURS = 5.0      # below this the rates are noise; the score is still printed but flagged

RE_BOT = re.compile(r"bot-(\d+)")
RE_DIED = re.compile(r"bot-(\d+): died on (\S+) \(\d+,\d+\) at level (\d+) to (.+?) \(npc config")
RE_OVER = re.compile(r"bot-(\d+): escape over after (\d+) s: (.*?)(?: \(|$)")
RE_VISIT = re.compile(r"bot-(\d+): spot \S+ [\d,]+ visit: ([\d.]+) min, (\d+) exp")


def score_clock(line, state):
	"""Seconds since the log's first midnight for a '[HH:MM:SS.mmm]' line prefix, or None; handles one-day rollovers."""
	try:
		sec = int(line[1:3]) * 3600 + int(line[4:6]) * 60 + int(line[7:9])
	except ValueError:
		return None
	if state["last"] is not None and sec + state["day"] < state["last"] - 43200:
		state["day"] += 86400
	sec += state["day"]
	state["last"] = sec
	return sec


def score_linear(value, worst, best):
	"""0-10 for value on the worst..best line (either direction), clamped."""
	if best == worst:
		return 0.0
	return 10.0 * max(0.0, min(1.0, (value - worst) / (best - worst)))


def score_collect(path, since_s):
	"""Stream the log once; return the measured numbers (see keys below). since_s None = whole log."""
	clock = {"last": None, "day": 0}
	level = {}          # bot -> current level
	online = {}         # bot -> time it was first seen in the game
	last_t = {}         # bot -> time up to which its online hours are already booked
	hours = {}          # band -> bot-seconds
	deaths = []         # (t, bot, level, kind)
	starts = {}         # bot -> [t of an escape/door-run start]
	overs = {}          # bot -> [(t, died)] of its "escape over" lines
	orphan_deaths = 0   # deaths of bots with no in-game line: no bot-hours, so kept out of the rate
	visits = {}         # band -> [exp, hours]
	counts = {"mana": 0, "nopath": 0, "noroute": 0}
	first_t = end_t = None

	def accrue(bot, t):
		lo = max(last_t[bot], since_s or 0)
		if t > lo:
			band = (level[bot] - 1) // 10 if bot in level else -1
			hours[band] = hours.get(band, 0.0) + (t - lo)
		last_t[bot] = max(last_t[bot], t)

	with open(path, "r", encoding="utf-8", errors="replace") as handle:
		for line in handle:
			if line[:1] != "[" or "bot-" not in line:
				continue
			t = score_clock(line, clock)
			if t is None:
				continue
			end_t = t
			first_t = t if first_t is None else first_t
			live = since_s is None or t >= since_s
			if " plan: " in line:
				cut = line.rfind("(level ")
				m = RE_BOT.search(line)
				if cut > 0 and m:
					bot = int(m.group(1))
					if bot in online:
						accrue(bot, t)
					try:
						level[bot] = int(line[cut + 7:].split(",", 1)[0])
					except ValueError:
						pass
			elif "' is in the game on " in line:
				bot = int(RE_BOT.search(line).group(1))
				if bot not in online:
					online[bot] = t
					last_t[bot] = t
			elif "died on" in line:
				m = RE_DIED.search(line)
				if m and live:
					bot, lv = int(m.group(1)), int(m.group(3))
					name = m.group(4)
					kind = name[4:-5] if name.startswith("npc.") and name.endswith(".name") else "named/player (config -1)"
					if bot in online:
						accrue(bot, t)
						level[bot] = lv
						deaths.append((t, bot, lv, kind))
					else:
						orphan_deaths += 1
			elif ": escapes on " in line or "runs for the door" in line:
				m = RE_BOT.search(line)
				if m and live:
					starts.setdefault(int(m.group(1)), []).append(t)
			elif "escape over after" in line:
				m = RE_OVER.search(line)
				if m and live:
					overs.setdefault(int(m.group(1)), []).append((t, "died" in m.group(3)))
			elif "visit: " in line and ": spot " in line:
				m = RE_VISIT.search(line)
				if m and live:
					bot = int(m.group(1))
					band = (level[bot] - 1) // 10 if bot in level else -1
					cell = visits.setdefault(band, [0, 0.0])
					cell[0] += int(m.group(3))
					cell[1] += float(m.group(2)) / 60.0
			elif "waits for it between fights" in line:
				counts["mana"] += 1 if live else 0
			elif "no path from" in line:
				counts["nopath"] += 1 if live else 0
			elif "no way round the route dangers" in line:
				counts["noroute"] += 1 if live else 0
	for bot in online:
		accrue(bot, end_t)
	# Escape episodes: a start of one bot within ESCAPE_WINDOW_S of the episode's FIRST start joins that episode.
	# Outcome: the bot's own first "escape over" line after the episode's first start (before the next episode's)
	# says whether it died; with no such line, a death within ESCAPE_WINDOW_S of the episode's LAST start counts.
	episodes = failed = by_over = by_death = 0
	death_times = {}
	for t, bot, lv, kind in deaths:
		death_times.setdefault(bot, []).append(t)
	for bot, times in starts.items():
		eps = []        # [first start, last start]
		for t in sorted(times):
			if eps and t - eps[-1][0] <= ESCAPE_WINDOW_S:
				eps[-1][1] = t
			else:
				eps.append([t, t])
		for i, (first, last) in enumerate(eps):
			limit = eps[i + 1][0] if i + 1 < len(eps) else None
			over = next((o for o in overs.get(bot, ()) if o[0] >= first and (limit is None or o[0] < limit)), None)
			episodes += 1
			if over is not None:
				by_over += 1
				failed += 1 if over[1] else 0
			else:
				by_death += 1
				failed += 1 if any(last <= d <= last + ESCAPE_WINDOW_S for d in death_times.get(bot, ())) else 0
	return {"first_t": first_t, "end_t": end_t, "hours": hours, "deaths": deaths, "episodes": episodes, "failed": failed,
		"by_over": by_over, "by_death": by_death, "orphan_deaths": orphan_deaths, "visits": visits, "counts": counts, "bots": len(online)}


def score_resolve_since(path, text):
	"""Turn a 'HH:MM' time of day into the log's absolute seconds (same clock as score_clock), or raise ValueError.
	A time before the log's start means the whole log, unless the log crosses midnight and the time falls after it."""
	m = re.fullmatch(r"([01]?\d|2[0-3]):([0-5]\d)", text.strip())
	if not m:
		raise ValueError("--since wants HH:MM (00:00-23:59), got '%s'" % asc(text))
	tod = int(m.group(1)) * 3600 + int(m.group(2)) * 60
	with open(path, "rb") as handle:
		head = handle.read(4096).decode("utf-8", errors="replace").splitlines()
		handle.seek(0, os.SEEK_END)
		handle.seek(max(0, handle.tell() - 65536))
		tail = handle.read().decode("utf-8", errors="replace").splitlines()
	stamps = [score_clock(l, {"last": None, "day": 0}) for l in head if l[:1] == "["]
	stamps = [s for s in stamps if s is not None]
	ends = [score_clock(l, {"last": None, "day": 0}) for l in tail if l[:1] == "["]
	ends = [s for s in ends if s is not None]
	if not stamps or not ends:
		raise ValueError("the log has no timestamped lines")
	first, last = stamps[0], ends[-1]
	if last < first:
		last += 86400
	for cand in (tod, tod + 86400):
		if first <= cand <= last:
			return cand
	if tod < first:
		return 0
	raise ValueError("--since %s is after the end of the log (%s)" % (text, hhmm(last)))


def band_name(band):
	return "?" if band < 0 else "%d-%d" % (band * 10 + 1, band * 10 + 10)


def hhmm(sec):
	return "%02d:%02d" % ((sec // 3600) % 24, (sec // 60) % 60)


def cmd_score(args):
	path = args.log or os.path.join(ROOT, ".claude", "scratch", "pm", "side", "bothost.log")
	if not os.path.exists(path):
		print("score: no log at %s" % asc(path))
		return 1
	since_s = None
	if args.since:
		try:
			since_s = score_resolve_since(path, args.since)
		except ValueError as err:
			print("score: %s" % asc(str(err)))
			return 2
	data = score_collect(path, since_s)
	hours = data["hours"]
	total_h = sum(hours.values()) / 3600.0
	deaths = data["deaths"]
	n_deaths = len(deaths)
	if total_h <= 0:
		print("score: no bot-hours in the log (no 'is in the game' lines)")
		return 1
	rate = n_deaths * 100.0 / total_h
	print("bot digest score: %s  window %s-%s  %d bots seen" % (asc(os.path.basename(path)), hhmm(since_s if since_s is not None else data["first_t"]), hhmm(data["end_t"]), data["bots"]))
	print("bot-hours: %.1f   deaths: %d   deaths per 100 bot-hours: %.2f" % (total_h, n_deaths, rate))
	print("note: the log has no session-end line (logout, disconnect, closed), so each bot counts as online from its first 'is in the game' line to the log's end; a bot that dropped out is overcounted")
	if data["orphan_deaths"]:
		print("note: %d more deaths are of bots with no in-game line in this log; they are left out of the rate" % data["orphan_deaths"])
	print("deaths per 100 bot-hours by level band (deaths / bot-hours -> rate):")
	by_band = {}
	for t, bot, lv, kind in deaths:
		by_band[(lv - 1) // 10] = by_band.get((lv - 1) // 10, 0) + 1
	for band in sorted(set(hours) | set(by_band)):
		bh = hours.get(band, 0.0) / 3600.0
		d = by_band.get(band, 0)
		rate_txt = "%.2f" % (d * 100.0 / bh) if bh >= 1.0 else "n/a (under 1 bot-hour)"
		print("  L%-7s %3d deaths / %7.1f bot-h -> %s" % (band_name(band), d, bh, rate_txt))
	kinds = {}
	for t, bot, lv, kind in deaths:
		kinds[kind] = kinds.get(kind, 0) + 1
	top = sorted(kinds.items(), key=lambda kv: -kv[1])
	if top:
		top3 = sum(c for _, c in top[:3])
		print("top killers: " + ", ".join("%s %d (%.0f%%)" % (asc(k), c, c * 100.0 / n_deaths) for k, c in top[:5]) + "; top 3 = %.0f%% of deaths" % (top3 * 100.0 / n_deaths))
	eps, failed = data["episodes"], data["failed"]
	esc_rate = (eps - failed) / eps if eps else None
	if eps:
		print("escapes: %d escape/door-run episodes, %d ended in a death -> success %.1f%% (judged by the escape's own over-line for %d, by a death within %d s of the last start for %d)"
			% (eps, failed, esc_rate * 100.0, data["by_over"], ESCAPE_WINDOW_S, data["by_death"]))
	else:
		print("escapes: none in the window (escape term left out of the score)")
	print("exp/h by band (visit exp / ALL bot-hours of the band, so hiding lowers it; visit share and target):")
	ratios = []
	for band in sorted(data["visits"]):
		exp, vh = data["visits"][band]
		bh = hours.get(band, 0.0) / 3600.0
		if bh < 1.0:
			continue
		eph = exp / bh
		target = EXP_TARGET_BY_BAND.get(band)
		note = ""
		if target:
			ratios.append((min(eph / (target * EXP_RATIO_FULL), 1.0), bh))
			note = "  target %d" % target
		print("  L%-7s %8.0f exp/bot-h over %6.1f bot-h, visiting %3.0f%% of it%s" % (band_name(band), eph, bh, min(vh / bh, 9.99) * 100.0, note))
	c = data["counts"]
	print("stuck/idle: the log has no stuck or idle duration marker; counted events: %d mana waits, %d walks with no path, %d route-danger refusals (%.1f/%.1f/%.1f per 100 bot-h); time lost is not measurable"
		% (c["mana"], c["nopath"], c["noroute"], c["mana"] * 100.0 / total_h, c["nopath"] * 100.0 / total_h, c["noroute"] * 100.0 / total_h))
	s_deaths = score_linear(rate, DEATHS_WORST, DEATHS_BEST)
	s_escape = score_linear(esc_rate, ESCAPE_WORST, ESCAPE_BEST) if esc_rate is not None else None
	wsum = sum(w for _, w in ratios)
	s_exp = 10.0 * sum(r * w for r, w in ratios) / wsum if wsum else None
	parts = [("deaths", s_deaths, SCORE_WEIGHT_DEATHS, "%.2f per 100 bot-h; 10 at %.1f, 0 at %.1f" % (rate, DEATHS_BEST, DEATHS_WORST)),
		("escape", s_escape, SCORE_WEIGHT_ESCAPE, ("%.1f%%" % (esc_rate * 100.0) if esc_rate is not None else "no data, left out") + "; 10 at %.0f%%, 0 at %.0f%%" % (ESCAPE_BEST * 100, ESCAPE_WORST * 100)),
		("exp/h", s_exp, SCORE_WEIGHT_EXP, "bot-hour-weighted share of the per-band target, capped at 1" if s_exp is not None else "no data, left out")]
	used = sum(w for _, s, w, _ in parts if s is not None)
	score = sum(s * w for _, s, w, _ in parts if s is not None) / used
	print("score components (0-10 x weight, weights re-scaled over the terms present):")
	for name, s, w, note in parts:
		print("  %-7s %s  (%s)" % (name, "%.2f x %.2f" % (s, w / used) if s is not None else "left out", note))
	flag = "  (under %.0f bot-hours: noise)" % SCORE_MIN_BOT_HOURS if total_h < SCORE_MIN_BOT_HOURS else ""
	print("SCORE: %.1f / 10%s" % (score, flag))
	return 0


def main():
	parser = argparse.ArgumentParser(description="Bot digest: collect, dedupe and report the bot host's live feeds.")
	sub = parser.add_subparsers(dest="cmd", required=True)
	collect = sub.add_parser("collect", help="one incremental pass (thought cursor + log byte offsets saved)")
	collect.add_argument("--watch", type=int, metavar="SECONDS", help="loop every SECONDS")
	collect.add_argument("--passes", type=int, default=0, help="with --watch: stop after N passes (testing)")
	report = sub.add_parser("report", help="write a digest file and print the compact summary")
	report.add_argument("--since-last", action="store_true", help="window starts at the previous report")
	report.add_argument("--minutes", type=int, default=10, help="window length without --since-last (default 10, max 90)")
	score = sub.add_parser("score", help="bot intelligence scorecard from a bot host stdout log (0-10, components printed)")
	score.add_argument("--log", help="log to read (default .claude/scratch/pm/side/bothost.log)")
	score.add_argument("--since", metavar="HH:MM", help="count only from this time of day")
	ack = sub.add_parser("ack", help="mark a pattern as known")
	ack.add_argument("pattern", nargs="?")
	ack.add_argument("--ticket")
	ack.add_argument("--list", action="store_true")
	ack.add_argument("--remove", action="store_true")
	parser.add_argument("--out-dir", help="state/digest folder (testing; default .claude/metrics/bot_digest)")
	parser.add_argument("--reports-dir", help="bot host reports folder (testing; default game/bot_server/bots/reports)")
	args = parser.parse_args()
	set_dirs(args.out_dir, args.reports_dir)
	return {"collect": cmd_collect, "report": cmd_report, "ack": cmd_ack, "score": cmd_score}[args.cmd](args)


if __name__ == "__main__":
	sys.exit(main())
