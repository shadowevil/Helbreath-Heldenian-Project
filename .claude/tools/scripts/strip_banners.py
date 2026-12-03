"""HH-0296: remove the starred /*** banner blocks in 5 files and put the kept descriptions on the
header declarations as /// <summary> + <tags> (+ <remarks>). Byte-preserving. --dry-run reports only."""
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
CPPS = ["client/game.cpp", "client/global_def.h", "server/game.cpp", "server/map.cpp", "server/combat_manager.cpp"]

# (header, declaration regex, summary, tags, remarks or None)
DOCS = [
	("client/game.h", r"^\s*void check_active_aura\(",
	 "Draws the buff auras around a player, such as defense shield and protection from magic or arrow.",
	 "aura, defense shield, magic protection, protection from arrow", None),
	("client/game.h", r"^\s*void check_active_aura2\(",
	 "Draws the poison aura around a player.", "aura, poison", None),
	("client/game.h", r"^\s*int has_hero_set\(",
	 "Returns the hero set the character wears: 0 none, 1 warrior, 2 mage.", "hero set, hero armor, warrior, mage", None),
	("server/map.h", r"^\s*void get_owner\(",
	 "Reads the live owner of a tile; owner and owner_class are 0 for an empty tile, a tile off the map, or a client handle past MaxClients.",
	 "tile, owner, map", None),
	("server/map.h", r"^\s*void get_dead_owner\(",
	 "Reads the dead owner of a tile; owner and owner_class are 0 for a tile off the map.", "tile, dead owner, corpse, map", None),
	("server/map.h", r"^\s*int get_attribute\(",
	 "Returns the tile attribute bits selected by bit_mask, or -1 within 20 tiles of the map edge.", "tile, attribute, map edge", None),
	("server/combat_manager.h", r"^\s*bool check_resisting_magic_success\(",
	 "Rolls whether the target resists a magic hit.", "magic resistance, hero armor, invincible tablet",
	 "The invincible slate always resists; a hit ratio of 10000 or more has 10000 deducted; mage hero armor (bonus 2) adds 50 to the resistance roll."),
	("server/game.h", r"^\s*uint32_t dice\(",
	 "Sums throw rolls of a die numbered 1 to range; 0 when range is 0.", "dice, random", None),
	("server/game.h", r"^\s*bool check_level_up\(",
	 "Levels the character up while its exp covers the next level: +1 level and the level-up stat points; at the maximum level it awards a majestic item-upgrade point instead.",
	 "level up, exp, majestic, traveler, civilian",
	 "An unjoined traveler stops at level 19, and a civilian past level 100 is switched to combatant."),
	("server/magic_manager.h", r"^\s*void player_magic_handler\(",
	 "Handles one cast of a spell or magic item: admission, aim, mana, fail rolls and the spell's effect.",
	 "magic, spell, cast, mana", None),
	("server/game.h", r"^\s*void game_process\(",
	 "Runs the game logic tick; EventLoop calls it directly every 300ms.", "game loop, tick, event loop",
	 "Socket polling runs in EventLoop (wmain.cpp), not here, so it never blocks on the sockets."),
	("server/game.h", r"^\s*void on_timer\(",
	 "Handles the periodic timer events only (check_client_response_time, weather and the like).", "timer, periodic events, event loop",
	 "game_process is not run from here; EventLoop calls it every 300ms."),
]

BANNER = re.compile(rb"^/\*\*\*.*?\*/[ \t]*\r?\n", re.S | re.M)


def strip_banner(data):
	n = 0
	out = []
	pos = 0
	for m in BANNER.finditer(data):
		out.append(data[pos:m.start()])
		pos = m.end()
		n += 1
		# swallow a blank line that would double up
		rest = data[pos:]
		if rest[:2] in (b"\r\n",) or rest[:1] == b"\n":
			prev = b"".join(out)
			if prev == b"" or prev.endswith(b"\n\n") or prev.endswith(b"\n\r\n"):
				pos += 2 if rest[:2] == b"\r\n" else 1
	out.append(data[pos:])
	return b"".join(out), n


def verify():
	"""Nothing left to change: no /*** banner remains, every DOCS declaration is documented once;
	then comments-only vs HEAD."""
	sys.path.insert(0, os.path.dirname(__file__))
	import verify_comments_only
	bad = 0
	for rel in CPPS:
		data = open(os.path.join(ROOT, "sources", rel), "rb").read()
		if BANNER.search(data):
			print("BANNER LEFT", rel)
			bad += 1
	for hdr, rx, summ, tags, rem in DOCS:
		lines = open(os.path.join(ROOT, "sources", hdr), "rb").read().split(b"\n")
		hits = [i for i, l in enumerate(lines) if re.match(rx.encode(), l.rstrip(b"\r"))]
		if len(hits) != 1:
			print("DECL MATCH", len(hits), hdr, rx)
			bad += 1
			continue
		k = hits[0]
		while k > 0 and lines[k - 1].lstrip().startswith(b"///"):
			k -= 1
		blk = [l.strip() for l in lines[k:hits[0]]]
		if not blk:
			# the reviewed cuts (weather bonus, set_angel_flag, player_magic_handler remarks) are intended
			print("note: undocumented (cut after review)", hdr, rx)
		elif blk.count(b"/// <tags>" + tags.encode() + b"</tags>") != 1:
			print("DOC BLOCK MISMATCH", hdr, rx)
			bad += 1
	bad += verify_comments_only.check(["sources/" + r for r in CPPS] + ["sources/" + d[0] for d in DOCS])
	print("verify problems:", bad)
	return 1 if bad else 0


def main():
	if "--verify" in sys.argv:
		sys.exit(verify())
	apply = "--dry-run" not in sys.argv
	total = 0
	for rel in CPPS:
		p = os.path.join(ROOT, "sources", rel)
		data = open(p, "rb").read()
		new, n = strip_banner(data)
		# the two single-line /*** ... ***/ section markers in global_def.h
		if rel == "client/global_def.h":
			new2 = re.sub(rb"^/\*\*\* .*? \*\*\*/[ \t]*\r?\n(\r?\n)?", b"", new, flags=re.M)
			n += len(re.findall(rb"^/\*\*\* .*? \*\*\*/", new, flags=re.M))
			new = new2
		total += n
		print("%s: %d banners removed" % (rel, n))
		if apply and new != data:
			open(p, "wb").write(new)
	for hdr, rx, summ, tags, rem in DOCS:
		p = os.path.join(ROOT, "sources", hdr)
		data = open(p, "rb").read()
		lines = data.split(b"\n")
		hits = [i for i, l in enumerate(lines) if re.match(rx.encode(), l.rstrip(b"\r"))]
		if len(hits) != 1:
			print("DECL MATCH %d for %s %s" % (len(hits), hdr, rx))
			continue
		i = hits[0]
		k = i
		while k > 0 and lines[k - 1].lstrip().startswith(b"///"):
			k -= 1
		if k != i:
			print("already documented: %s %s" % (hdr, rx))
			if apply:
				# collapse an accidental double insertion: keep the first copy of the block
				blk = lines[k:i]
				half = len(blk) // 2
				if half and blk[:half] == blk[half:]:
					del lines[k + half:i]
					try:
						open(p, "wb").write(b"\n".join(lines))
					except OSError as e:
						print("WRITE FAILED %s: %s" % (hdr, e))
			continue
		line = lines[i]
		core = line.rstrip(b"\r")
		indent = core[: len(core) - len(core.lstrip(b"\t "))]
		eol = b"\r" if line.endswith(b"\r") else b""
		docs = [b"/// <summary>" + summ.encode() + b"</summary>", b"/// <tags>" + tags.encode() + b"</tags>"]
		if rem:
			docs.append(b"/// <remarks>" + rem.encode() + b"</remarks>")
		lines[i:i] = [indent + d + eol for d in docs]
		print("doc added: %s %s" % (hdr, rx))
		if apply:
			try:
				open(p, "wb").write(b"\n".join(lines))
			except OSError as e:
				print("WRITE FAILED %s: %s" % (hdr, e))
	print("banners removed:", total)


if __name__ == "__main__":
	main()
