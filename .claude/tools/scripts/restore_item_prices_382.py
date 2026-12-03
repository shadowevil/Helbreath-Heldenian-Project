"""HH-0326 (d-087): give the 195 items that exist only in 3.82 their 3.82 price (sell_price, column index 15).

These ids are not in the original item config, so d-083 left them alone; the user ruled "Yes adopt 3.82". The
table is the old 3.82 price column (old_main.sql) for each id, from the HH-0315 editor's list
(.claude/scratch/editor/hh0315/oursonly.txt, 2026-11-29).

Usage:
  python restore_item_prices_382.py --dry-run   print every change; writes nothing
  python restore_item_prices_382.py             apply (bytes-preserving: only the price digits change)
  python restore_item_prices_382.py --verify    every table id equals its 3.82 price and is not a 2.20 id
"""
import sys

from restore_item_prices_220 import PRICES_220, ROOT, SQL_REL, ascii_name, read_rows

PRICES_382 = {
	113: 500, 232: 300, 237: 100, 276: 4000, 403: 16000, 404: 16000, 405: 16000, 406: 16000,
	407: 12000, 408: 12000, 409: 12000, 410: 12000, 411: 40000, 412: 40000, 413: 40000, 414: 40000,
	415: 30000, 416: 30000, 417: 30000, 418: 30000, 419: 14000, 420: 14000, 421: 14000, 422: 14000,
	423: 22000, 424: 22000, 425: 22000, 426: 22000, 427: 2000, 428: 2000, 429: 1000, 615: 8000,
	616: 25000, 617: 3000, 618: 8000, 646: 20000, 647: 20000, 648: 10000, 656: 10000, 657: 10000,
	658: 10, 659: 10, 660: 200, 706: 2400, 707: 3500, 708: 3000, 710: 6000, 711: 2400,
	712: 1200, 713: 3000, 714: 6000, 715: 2000, 716: 2000, 717: 3000, 718: 3000, 719: 1000,
	720: 2400, 721: 600, 722: 50000, 723: 25000, 724: 2400, 725: 3500, 726: 3000, 727: 3700,
	728: 6000, 729: 2400, 730: 1200, 731: 3000, 732: 6000, 733: 2000, 734: 10000, 735: 10000,
	737: 3700, 738: 6000, 745: 3700, 746: 6000, 750: 4000, 751: 5000, 752: 1500, 753: 3000,
	754: 4000, 755: 5000, 756: 1500, 757: 3000, 760: 6000, 761: 9000, 762: 15000, 765: 1000,
	770: 18000, 771: 18000, 780: 2000, 781: 2000, 782: 2000, 800: 100, 801: 100, 802: 100,
	803: 150, 804: 150, 805: 200, 806: 200, 807: 250, 808: 250, 809: 300, 810: 300,
	811: 350, 812: 350, 813: 400, 814: 450, 820: 120, 821: 120, 822: 180, 823: 180,
	824: 200, 825: 200, 826: 240, 827: 240, 828: 300, 829: 300, 830: 360, 831: 360,
	832: 400, 840: 2000, 841: 2000, 842: 2000, 843: 15000, 844: 10000, 845: 12000, 846: 18000,
	847: 14000, 848: 14000, 849: 12000, 850: 8000, 851: 6000, 852: 100, 853: 100, 857: 100,
	858: 20000, 859: 20000, 860: 20000, 861: 12000, 862: 12000, 863: 14000, 864: 14000, 865: 10000,
	866: 10000, 867: 1, 868: 1, 869: 1, 870: 1, 871: 1, 873: 6000, 874: 7000,
	875: 300, 876: 300, 877: 300, 878: 300, 879: 300, 880: 300, 881: 100, 882: 100,
	883: 100, 884: 100, 885: 100, 886: 100, 887: 100, 888: 100, 889: 100, 890: 100,
	1085: 50000, 1086: 19000, 1087: 19000, 1088: 19000, 1089: 19000, 1090: 39800, 1091: 39800, 1092: 39800,
	1093: 39800, 1094: 7000, 1095: 7000, 1096: 7000, 1097: 7000, 1098: 2250, 1099: 2250, 1100: 2250,
	1101: 2250, 1102: 5000, 1103: 3000, 1104: 3000, 1105: 3000, 1106: 500, 1107: 1000, 1108: 3000,
	1109: 3000, 1110: 3000, 1111: 3000,
}


def main():
	path = ROOT + SQL_REL
	rows, lines = read_rows(open(path, "rb").read())
	overlap = sorted(set(PRICES_382) & set(PRICES_220))
	missing = sorted(i for i in PRICES_382 if i not in rows)
	if overlap or missing:
		print("ERROR: in the 2.20 table %s; not in the file %s" % (overlap, missing))
		return 1
	if "--verify" in sys.argv:
		bad = [i for i in PRICES_382 if rows[i][1] != PRICES_382[i]]
		print("table ids: %d, not equal to the 3.82 price: %d %s" % (len(PRICES_382), len(bad), bad))
		print("VERIFY", "PASS" if not bad else "FAIL")
		return 1 if bad else 0
	changed = 0
	for item_id in sorted(PRICES_382):
		name, old, n, (a, b) = rows[item_id]
		new = PRICES_382[item_id]
		if old == new:
			continue
		print("%d %s: %d -> %d" % (item_id, ascii_name(name), old, new))
		changed += 1
		line = lines[n]
		pad = len(line[a:b]) - len(line[a:b].lstrip())
		lines[n] = line[:a + pad] + str(new) + line[b:]
	print("ids %d, changed %d, unchanged %d" % (len(PRICES_382), changed, len(PRICES_382) - changed))
	if "--dry-run" in sys.argv:
		print("dry run: nothing written")
		return 0
	open(path, "wb").write("".join(lines).encode("latin-1"))
	print("written")
	return 0


if __name__ == "__main__":
	sys.exit(main())
