"""HH-0315 (d-083): restore the 2.20-era item prices in items.data.sql (sell_price, column index 15).

Source: Original-Helbreath/2.20-World-Log-Server-Files, game-server-push/Item.cfg, Item2.cfg and Item3.cfg
(commit 7df00741 on stable; identical to branch original apart from the README). The Price column of those files
is the base price: the server stores abs(price), a negative value only marks "not for sale" (2.20 Game.cpp
9688-9693). The table below is abs(price) for every id present in both the cfg and items.data.sql (350 ids).
The cfg files are the 2.03 copies the org found in the 2.20 server import; no official 2.20 copy is known.

Usage:
  python restore_item_prices_220.py --dry-run   print every change (id, name, old -> new); writes nothing
  python restore_item_prices_220.py             apply (bytes-preserving: only the price digits change)
  python restore_item_prices_220.py --verify    every table id equals its price, and git HEAD differs only there
"""
import subprocess
import sys

ROOT = "C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project/"
SQL_REL = "sources/database/gamedata/items.data.sql"
PRICE_COL = 15
PREFIX = 'INSERT INTO "items"'

PRICES_220 = {
	1: 25, 2: 55, 3: 55, 4: 100, 6: 35, 7: 35, 8: 50, 9: 200,
	11: 100, 12: 50, 13: 200, 14: 100, 15: 90, 16: 350, 17: 180, 18: 650,
	19: 2600, 20: 100000, 22: 250, 23: 150, 24: 600, 25: 200, 26: 800, 27: 3200,
	28: 250, 29: 1000, 30: 4000, 31: 200, 32: 800, 33: 3200, 34: 300, 35: 1300,
	36: 5200, 37: 1000, 38: 250, 39: 1100, 40: 4400, 41: 400, 42: 300, 43: 1200,
	44: 4800, 45: 450, 46: 400, 47: 1800, 48: 7200, 49: 600, 50: 500, 51: 2300,
	52: 9200, 53: 700, 54: 700, 55: 3300, 56: 13200, 57: 1000, 59: 100, 60: 350,
	61: 1400, 62: 180, 63: 700, 64: 2800, 65: 200, 66: 800, 67: 3200, 68: 560,
	69: 1200, 70: 4800, 71: 700, 72: 2000, 73: 8000, 74: 52000, 75: 100, 76: 200,
	77: 1, 78: 5, 79: 100, 80: 150, 81: 250, 82: 300, 83: 450, 84: 700,
	85: 1300, 86: 1500, 87: 1800, 88: 5, 89: 5, 90: 1, 91: 10, 92: 65,
	93: 10, 94: 65, 95: 10, 96: 65, 97: 200, 98: 5, 99: 10, 100: 30,
	101: 400, 102: 200, 103: 100, 104: 30, 105: 100, 106: 100, 107: 100, 108: 100,
	109: 100, 110: 100, 111: 100, 112: 100, 114: 120, 115: 560, 116: 330, 117: 100,
	188: 57, 189: 175, 190: 55, 191: 50, 192: 32, 193: 34, 194: 170, 195: 270,
	196: 160, 197: 90, 198: 600, 199: 90, 200: 320, 201: 70, 202: 70, 203: 70,
	204: 75, 205: 95, 206: 50, 207: 193, 208: 56, 209: 230, 210: 340, 211: 200,
	212: 840, 213: 215, 214: 215, 215: 50, 216: 55, 217: 55, 218: 90, 219: 50,
	220: 10, 221: 50, 222: 145, 223: 180, 224: 335, 225: 70, 226: 100, 227: 1000,
	230: 100, 231: 500, 235: 100, 236: 1500, 245: 100, 246: 100, 247: 100, 248: 100,
	250: 100, 256: 5000, 257: 2500, 258: 1000, 259: 8200, 270: 300, 271: 400, 272: 500,
	273: 700, 274: 4000, 275: 5000, 290: 21000, 291: 10000, 292: 32000, 300: 2250, 305: 39800,
	308: 7000, 311: 19000, 315: 1000, 316: 500, 331: 700, 332: 350, 333: 750, 334: 2750,
	335: 2500, 336: 2450, 337: 1800, 338: 1000, 350: 3000, 351: 2000, 352: 2000, 353: 2000,
	354: 1500, 355: 50, 356: 1000, 357: 100, 358: 300, 360: 100, 361: 100, 362: 100,
	363: 100, 364: 100, 365: 100, 366: 100, 367: 100, 368: 100, 369: 100, 370: 100,
	371: 100, 372: 100, 373: 100, 374: 100, 375: 100, 380: 100, 381: 100, 382: 100,
	385: 100, 386: 100, 390: 600, 391: 1200, 400: 2000, 401: 2000, 402: 1000, 450: 20,
	451: 100, 453: 20, 454: 400, 455: 500, 456: 1200, 457: 900, 458: 4500, 459: 80,
	460: 20, 461: 400, 462: 1000, 470: 200, 471: 20, 472: 400, 473: 150, 474: 180,
	475: 500, 476: 1200, 477: 900, 478: 4500, 479: 200, 480: 80, 481: 20, 482: 400,
	483: 1000, 484: 350, 490: 31000, 491: 25000, 492: 25000, 500: 500, 501: 200, 502: 500,
	503: 100, 504: 100, 505: 100, 506: 1000, 507: 50, 508: 50, 511: 100, 513: 100,
	515: 100, 517: 100, 520: 1000, 521: 1500, 522: 500, 530: 10, 531: 10, 532: 10,
	533: 10, 534: 10, 540: 3000, 541: 5000, 542: 2000, 543: 6000, 544: 5000, 545: 50000,
	546: 2000, 547: 6000, 548: 210, 549: 140, 550: 250, 551: 300, 552: 140, 553: 820,
	554: 140, 560: 3500, 570: 100, 571: 200, 572: 400, 573: 50, 574: 500, 575: 250,
	576: 500, 577: 150, 580: 6000, 581: 48000, 582: 2400, 590: 2000, 591: 2000, 600: 800,
	601: 1500, 602: 800, 603: 1500, 610: 31000, 611: 31000, 612: 25000, 613: 31000, 614: 31000,
	620: 45000, 621: 45000, 622: 45000, 630: 10000, 631: 19000, 632: 10000, 633: 10000, 634: 10000,
	635: 10000, 636: 10000, 637: 20000, 638: 20000, 639: 20000, 640: 20000, 641: 20000, 642: 20000,
	643: 20000, 644: 20000, 645: 20000, 650: 2750, 671: 3200, 672: 3500, 673: 3700, 674: 3000,
	675: 6000, 676: 6000, 677: 3000, 678: 3000, 679: 3500, 680: 3500, 681: 2400, 682: 2400,
	683: 6000, 684: 5500, 685: 3000, 686: 3000, 687: 2400, 688: 2400,
}


def value_spans(line):
	"""Return [(start, end)] of each top-level value inside the VALUES (...) list, quote-aware."""
	pos = line.index("VALUES (") + 8
	spans = []
	start = pos
	quoted = False
	i = pos
	while i < len(line):
		c = line[i]
		if quoted:
			if c == "'":
				if line[i + 1] == "'":
					i += 1
				else:
					quoted = False
		elif c == "'":
			quoted = True
		elif c == "," or c == ")":
			spans.append((start, i))
			start = i + 1
			if c == ")":
				break
		i += 1
	return spans


def read_rows(raw):
	"""Return ({id: (name, price, line_index, price_span)}, lines) with latin-1 lines, newlines kept."""
	lines = raw.decode("latin-1").splitlines(keepends=True)
	rows = {}
	for n, line in enumerate(lines):
		if not line.startswith(PREFIX):
			continue
		sp = value_spans(line)
		item_id = int(line[sp[0][0]:sp[0][1]].strip())
		name = line[sp[1][0]:sp[1][1]].strip().strip("'")
		rows[item_id] = (name, int(line[sp[PRICE_COL][0]:sp[PRICE_COL][1]].strip()), n, sp[PRICE_COL])
	return rows, lines


def ascii_name(name):
	return name.encode("ascii", "replace").decode("ascii")


def run_apply(dry):
	path = ROOT + SQL_REL
	rows, lines = read_rows(open(path, "rb").read())
	missing = sorted(i for i in PRICES_220 if i not in rows)
	if missing:
		print("ERROR: ids in the table but not in the file: %s" % missing)
		return 1
	changed = 0
	for item_id in sorted(PRICES_220):
		name, old, n, (a, b) = rows[item_id]
		new = PRICES_220[item_id]
		if old == new:
			continue
		print("%d %s: %d -> %d" % (item_id, ascii_name(name), old, new))
		changed += 1
		line = lines[n]
		pad = len(line[a:b]) - len(line[a:b].lstrip())
		lines[n] = line[:a + pad] + str(new) + line[b:]
	print("matched %d, changed %d, unchanged %d" % (len(PRICES_220), changed, len(PRICES_220) - changed))
	if not dry:
		open(path, "wb").write("".join(lines).encode("latin-1"))
		print("written")
	return 0


def run_verify():
	now_rows, now_lines = read_rows(open(ROOT + SQL_REL, "rb").read())
	bad = [i for i in PRICES_220 if now_rows[i][1] != PRICES_220[i]]
	print("table ids: %d, not equal to the 2.20 price: %d %s" % (len(PRICES_220), len(bad), bad))
	head = subprocess.run(["git", "-C", ROOT, "show", "HEAD:" + SQL_REL], capture_output=True, check=True).stdout
	head_rows, head_lines = read_rows(head)
	problems = []
	if len(head_lines) != len(now_lines) or set(head_rows) != set(now_rows):
		problems.append("line or id set differs from HEAD")
	else:
		for n, (h, c) in enumerate(zip(head_lines, now_lines)):
			if h == c:
				continue
			if not h.startswith(PREFIX):
				problems.append("non-item line %d changed" % n)
				continue
			hs, cs = value_spans(h), value_spans(c)
			item_id = int(h[hs[0][0]:hs[0][1]])
			if item_id not in PRICES_220:
				problems.append("id %d changed but is not in the table" % item_id)
			a, b = hs[PRICE_COL]
			ca, cb = cs[PRICE_COL]
			if h[:a] != c[:ca] or h[b:] != c[cb:]:
				problems.append("id %d changed outside the price column" % item_id)
	print("git HEAD comparison: %d problem(s) %s" % (len(problems), problems[:10]))
	ok = not bad and not problems
	print("VERIFY " + ("PASS" if ok else "FAIL"))
	return 0 if ok else 1


if __name__ == "__main__":
	args = sys.argv[1:]
	if args == ["--verify"]:
		sys.exit(run_verify())
	elif args in ([], ["--dry-run"]):
		sys.exit(run_apply("--dry-run" in args))
	else:
		print("usage: restore_item_prices_220.py [--dry-run | --verify]")
		sys.exit(2)
