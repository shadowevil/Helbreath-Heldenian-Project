"""HH-0296: prove HEAD -> working tree changes only comments/blank lines in the files listed in
.claude/scratch/editor/hh0296/files.txt (plus extra paths on argv). Normalise: drop /*** banner blocks,
whole-line // comments and blank lines, strip CR and trailing whitespace; the rest must be identical."""
import os
import re
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
BANNER = re.compile(rb"^/\*\*\*.*?\*/[ \t]*\r?\n", re.S | re.M)


def norm(data):
	data = data.removeprefix(b"\xef\xbb\xbf")
	data = BANNER.sub(b"", data)
	out = []
	for l in data.split(b"\n"):
		s = l.rstrip(b"\r").rstrip()
		t = s.strip()
		if not t or t.startswith(b"//"):
			continue
		out.append(s)
	return out


def main():
	files = [x.strip() for x in open(os.path.join(ROOT, ".claude/scratch/editor/hh0296/files.txt")) if x.strip()]
	files += sys.argv[1:]
	return 1 if check(files) else 0


def check(files):
	"""Returns the number of files whose non-comment code differs from HEAD."""
	bad = 0
	changed = 0
	for f in sorted(set(files)):
		head = subprocess.run(["git", "show", "HEAD:" + f], cwd=ROOT, capture_output=True).stdout
		now = open(os.path.join(ROOT, f), "rb").read()
		if head == now:
			continue
		changed += 1
		if norm(head) != norm(now):
			bad += 1
			print("CODE DIFFERS:", f)
	print("files changed %d, code-differs %d" % (changed, bad))
	return bad


if __name__ == "__main__":
	sys.exit(main())
