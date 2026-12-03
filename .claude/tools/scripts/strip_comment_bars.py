"""HH-0296: remove //////// bar lines and the VC++ file-header boilerplate they wrap.

Modes: --dry-run (log only), --verify (checks the result is comment/blank-only change),
no flag = apply (needs a prior --verify unless --skip-verify). Byte-preserving (CRLF/LF/BOM kept).
Logs: .claude/scratch/tools/bulk/strip_comment_bars_{dry_run,verify}.log
"""
import argparse
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
SCOPES = ["sources/client", "sources/server", "sources/dependencies/shared", "sources/sfml_engine"]
EXCL_PREFIX = ["sources/dependencies/shared/packet/", "sources/dependencies/shared/net/net_messages.h"]
EXCL_PARTS = ["/includes/", "/SQLite", "sqlite3", "miniaudio"]
LOGDIR = os.path.join(ROOT, ".claude", "scratch", "tools", "bulk")

BAR = re.compile(rb"^\s*/{6,}\s*$")
COMMENT = re.compile(rb"^\s*//")
EMPTY_CMT = re.compile(rb"^\s*//\s*$")
BOILER = [
	re.compile(rb"^\s*//\s*\S+\.(cpp|h|hpp)\s*:?\s*(.*(implementation|interface) (of|for)\b.*)?$", re.I),
	re.compile(rb"^\s*//\s*Part of (the )?(SFMLEngine static library|shared interface layer.*)\s*$", re.I),
	re.compile(rb"^\s*//\s*Construction/Destruction\s*$", re.I),
]


def is_boiler(line, fname):
	for rx in BOILER:
		if rx.match(line):
			return True
	return False


def files():
	out = []
	for s in SCOPES:
		for dp, dn, fn in os.walk(os.path.join(ROOT, s)):
			for f in fn:
				if not f.endswith((".cpp", ".h")):
					continue
				p = os.path.join(dp, f)
				rel = os.path.relpath(p, ROOT).replace("\\", "/")
				if any(rel.startswith(x) for x in EXCL_PREFIX):
					continue
				if any(x in rel for x in EXCL_PARTS):
					continue
				out.append((p, rel))
	return sorted(out)


def process(data, fname):
	"""Returns (new_bytes, removed_bars, removed_boiler, kept_lines)."""
	lines = data.split(b"\n")
	stripped = [l.rstrip(b"\r").lstrip(b"\xef\xbb\xbf") for l in lines]
	n = len(lines)
	drop = [False] * n
	bars = boil = kept = 0
	i = 0
	while i < n:
		if not BAR.match(stripped[i]):
			i += 1
			continue
		# find the contiguous // run around this bar
		s = i
		while s > 0 and COMMENT.match(stripped[s - 1]):
			s -= 1
		e = i
		while e + 1 < n and COMMENT.match(stripped[e + 1]):
			e += 1
		# a run may contain several bars; process whole run once
		run = list(range(s, e + 1))
		keep = []
		for k in run:
			if BAR.match(stripped[k]):
				bars += 1
				drop[k] = True
			elif is_boiler(stripped[k], fname):
				boil += 1
				drop[k] = True
			else:
				keep.append(k)
		# drop empty "//" lines at the edges and doubled ones among the kept lines
		while keep and EMPTY_CMT.match(stripped[keep[0]]):
			drop[keep[0]] = True
			keep.pop(0)
		while keep and EMPTY_CMT.match(stripped[keep[-1]]):
			drop[keep[-1]] = True
			keep.pop()
		kept += len(keep)
		i = e + 1
	def blank(l):
		return l.strip(b"\r\xef\xbb\xbf") == b""

	res = []
	gap = False  # a line was dropped since the last kept line
	for k, l in enumerate(lines):
		if drop[k]:
			gap = True
			continue
		if gap and blank(l) and (not res or blank(res[-1])):
			gap = False
			continue
		gap = False
		res.append(l)
	if lines[0].startswith(b"\xef\xbb\xbf") and res and not res[0].startswith(b"\xef\xbb\xbf"):
		res[0] = b"\xef\xbb\xbf" + res[0]
	return b"\n".join(res), bars, boil, kept


def run_dry(apply, log):
	tot = [0, 0, 0, 0]
	touched = []
	for p, rel in files():
		data = open(p, "rb").read()
		if b"//////" not in data:
			continue
		new, b, bo, k = process(data, os.path.basename(p))
		if new == data:
			continue
		touched.append((p, rel, data, new))
		tot[0] += b
		tot[1] += bo
		tot[2] += k
		tot[3] += 1
		log.write("%s: bars %d, boilerplate %d, real lines kept %d\n" % (rel, b, bo, k))
		if apply:
			open(p, "wb").write(new)
	log.write("TOTAL bars %d boilerplate %d kept %d files %d\n" % tuple(tot))
	print("bars %d boilerplate %d kept %d files %d" % tuple(tot))
	return touched


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("--dry-run", action="store_true")
	ap.add_argument("--verify", action="store_true")
	ap.add_argument("--skip-verify", action="store_true")
	a = ap.parse_args()
	os.makedirs(LOGDIR, exist_ok=True)
	if a.dry_run:
		with open(os.path.join(LOGDIR, "strip_comment_bars_dry_run.log"), "w") as lg:
			run_dry(False, lg)
		return 0
	if a.verify:
		bad = 0
		with open(os.path.join(LOGDIR, "strip_comment_bars_verify.log"), "w") as lg:
			for p, rel, old, new in run_dry(False, lg):
				ol = [x.removeprefix(b"\xef\xbb\xbf") for x in old.split(b"\n")]
				nl = [x.removeprefix(b"\xef\xbb\xbf") for x in new.split(b"\n")]
				if old.startswith(b"\xef\xbb\xbf") != new.startswith(b"\xef\xbb\xbf"):
					lg.write("BOM CHANGE %s\n" % rel)
					bad += 1
				# every removed line must be a comment or blank; every kept line unchanged and in order
				it = iter(nl)
				cur = next(it, None)
				for l in ol:
					if cur is not None and l == cur:
						cur = next(it, None)
					else:
						s = l.rstrip(b"\r").lstrip(b"\xef\xbb\xbf").strip()
						if s and not s.startswith(b"//"):
							lg.write("NON-COMMENT REMOVED %s: %r\n" % (rel, l))
							bad += 1
				if cur is not None:
					lg.write("ORDER MISMATCH %s\n" % rel)
					bad += 1
				if (b"\r\n" in old) != (b"\r\n" in new):
					lg.write("EOL CHANGE %s\n" % rel)
					bad += 1
			lg.write("VERIFY problems: %d\n" % bad)
		print("verify problems:", bad)
		return 1 if bad else 0
	if not a.skip_verify and not os.path.exists(os.path.join(LOGDIR, "strip_comment_bars_verify.log")):
		print("run --verify first")
		return 1
	with open(os.path.join(LOGDIR, "strip_comment_bars_apply.log"), "w") as lg:
		run_dry(True, lg)
	return 0


if __name__ == "__main__":
	sys.exit(main())
