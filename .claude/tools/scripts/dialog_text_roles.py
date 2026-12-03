"""HH-0151 / d-046: map the mechanical dialog text colours to the shared dialog text roles.

Mode 2 bulk script. Usage (run from anywhere; paths are absolute):
    python dialog_text_roles.py --dry-run     full per-site log, converted and skipped, no writes
    python dialog_text_roles.py --verify      collision / sanity scan, no writes
    python dialog_text_roles.py               apply (needs a prior --verify log, or --skip-verify)
    --include-white   also map GameColors::UIWhite -> value (default off: not in the d-046 mapping)

Mapping (GameColors -> role): UILabel -> label, UIMagicBlue -> body, UIBlack -> value, UIDisabled -> disabled,
UIWarningRed -> warning, UIMenuHighlight -> selected.

Converted forms (the colour must be the whole argument; anything else is listed as not converted):
  put_string(.., GameColors::X)            -> put_string(.., hb::client::dialog_text::role::R)
  put_aligned_string(.., GameColors::X)    -> same
  [ns::]TextStyle::from_color(GameColors::X) -> hb::client::dialog_text::style(hb::client::dialog_text::role::R)
  draw_stat_value / draw_value (last arg)  -> hb::client::dialog_text::color(role::R)  (colour only; those helpers
                                              draw through put_string(Color), so no shadow yet - listed in the log)
Skipped on purpose: EXCLUDED_FILES, ternaries, assignments, other callees, adjacent same-text duplicate draws
(fake bold or hand-made shadow), with_highlight / with_shadow styles (never matched).
"""
import argparse
import re
import sys
from pathlib import Path

ROOT = Path(r"C:\Users\ShadowEvil\source\Helbreath-Heldenian-Project")
CLIENT = ROOT / "sources" / "client"
LOG_DIR = ROOT / ".claude" / "scratch" / "tools" / "bulk"
OUT_DIR = ROOT / ".claude" / "scratch" / "coordinator" / "hh0151"
NAME = "dialog_text_roles"

MAP = {
	"UILabel": "label",
	"UIMagicBlue": "body",
	"UIBlack": "value",
	"UIDisabled": "disabled",
	"UIWarningRed": "warning",
	"UIMenuHighlight": "selected",
}
OPTIONAL_WHITE = {"UIWhite": "value"}

EXCLUDED_FILES = {
	"dialog_box_item_upgrade.cpp": "numbers on the nested leather inset need judgement",
	"dialog_box_commander.cpp": "map-overlay dialog, already light text with shadow",
	"dialog_box_constructor.cpp": "map-overlay dialog, already light text with shadow",
	"dialog_box_soldier.cpp": "map-overlay dialog, already light text with shadow",
	"dialog_box_sys_menu.cpp": "converted by hand (reference conversion)",
	"dialog_box_hud_panel.cpp": "HUD bar art, not stone; has a hand-made shadow",
}

ROLE_NS = "hb::client::dialog_text::role::"
DT_NS = "hb::client::dialog_text::"
CPP_KEYWORDS = {"register", "default", "class", "new", "delete", "template", "this"}

TOKEN_RE = re.compile(r"GameColors::(UI\w+)\b")
STRING_CALLS = {"put_string", "put_aligned_string"}
COLOR_HELPERS = {"draw_stat_value", "draw_value"}


def split_args(text):
	args, depth, cur, in_str, esc = [], 0, [], False, False
	for ch in text:
		if in_str:
			cur.append(ch)
			if esc:
				esc = False
			elif ch == "\\":
				esc = True
			elif ch == '"':
				in_str = False
			continue
		if ch == '"':
			in_str = True
			cur.append(ch)
		elif ch in "([{":
			depth += 1
			cur.append(ch)
		elif ch in ")]}":
			depth -= 1
			cur.append(ch)
		elif ch == "," and depth == 0:
			args.append("".join(cur).strip())
			cur = []
		else:
			cur.append(ch)
	args.append("".join(cur).strip())
	return args


def enclosing_call(src, pos):
	"""Index of the unmatched '(' before pos (skipping strings is approximated: strings rarely hold parens
	before a colour token on the same call), and the callee identifier before it."""
	depth = 0
	i = pos - 1
	while i >= 0:
		c = src[i]
		if c == ")":
			depth += 1
		elif c == "(":
			if depth == 0:
				break
			depth -= 1
		elif c == ";" and depth == 0:
			return None, None
		i -= 1
	if i < 0:
		return None, None
	j = i
	while j > 0 and src[j - 1] in " \t":
		j -= 1
	k = j
	while k > 0 and (src[k - 1].isalnum() or src[k - 1] in "_:"):
		k -= 1
	return i, src[k:j]


def call_end(src, open_idx):
	depth = 0
	in_str = False
	esc = False
	for i in range(open_idx, len(src)):
		c = src[i]
		if in_str:
			if esc:
				esc = False
			elif c == "\\":
				esc = True
			elif c == '"':
				in_str = False
			continue
		if c == '"':
			in_str = True
		elif c == "(":
			depth += 1
		elif c == ")":
			depth -= 1
			if depth == 0:
				return i
	return -1


def stmt_bounds(src, pos):
	a = max(src.rfind(";", 0, pos), src.rfind("{", 0, pos), src.rfind("}", 0, pos)) + 1
	b = src.find(";", pos)
	return a, (b + 1 if b >= 0 else len(src))


def norm_tail(call_text):
	"""Arguments after the first (x) with the colour/style removed: equal tails on adjacent statements = a duplicate draw."""
	inner = call_text[call_text.find("(") + 1:call_text.rfind(")")]
	args = split_args(inner)
	return tuple(re.sub(r"\s+", " ", a) for a in args[1:-1]), args[0] if args else ""


def analyse(path, mapping):
	src = path.read_bytes().decode("latin-1")
	edits = []     # (start, end, replacement, kind, role, line)
	skipped = []   # (line, reason, text)
	line_of = lambda p: src.count("\n", 0, p) + 1
	for m in TOKEN_RE.finditer(src):
		name = m.group(1)
		if name not in mapping:
			continue
		role = mapping[name]
		pos = m.start()
		line = line_of(pos)
		open_idx, callee = enclosing_call(src, pos)
		ctx = src[src.rfind("\n", 0, pos) + 1:src.find("\n", pos)].strip()[:150]
		if callee is None:
			skipped.append((line, "not a call argument (variable / assignment / initializer)", ctx))
			continue
		short = callee.split("::")[-1]
		after = src[m.end():m.end() + 40]
		# Ternary or other expression around the token
		before = src[max(0, pos - 6):pos]
		if re.match(r"\s*[:?]", after) or re.search(r"[?:]\s*$", before.replace("::", "")) or re.match(r"\s*(\?|:(?!:)|&&|\|\|)", after):
			skipped.append((line, "inside a ternary / expression", ctx))
			continue
		if short == "from_color" and callee.endswith("TextStyle::from_color") and re.match(r"\s*\)", after):
			cend = call_end(src, open_idx)
			start = open_idx - len(callee)
			while start > 0 and src[start - 1] in " \t":
				start -= 1
			edits.append((start, cend + 1, f"{DT_NS}style({ROLE_NS}{role})", "style", role, line))
		elif short in STRING_CALLS and re.match(r"\s*\)", after):
			edits.append((m.start(), m.end(), f"{ROLE_NS}{role}", "string", role, line))
		elif short in COLOR_HELPERS and re.match(r"\s*\)", after):
			edits.append((m.start(), m.end(), f"{DT_NS}color({ROLE_NS}{role})", "color", role, line))
		else:
			skipped.append((line, f"argument of {callee}() that is not converted", ctx))
	# pair filter (d-046 shadow rule): a draw whose arguments match the previous or next draw call, apart from the
	# colour / style and coordinates that differ by exactly 1, is a fake-bold or hand-made shadow pair: skip it
	calls = find_draw_calls(src)
	kept = []
	for e in edits:
		start, end, rep, kind, role, line = e
		if kind == "color":
			kept.append(e)
			continue
		idx = next((i for i, c in enumerate(calls) if c[0] <= start < c[1]), None)
		dup = False
		if idx is not None:
			for j in (idx - 1, idx + 1):
				if 0 <= j < len(calls) and is_offset_pair(calls[idx], calls[j]):
					dup = True
		if dup:
			skipped.append((line, "offset same-text draw (fake bold or hand-made shadow)", src[calls[idx][0]:calls[idx][1]].strip()[:150]))
		else:
			kept.append(e)
	return src, kept, skipped


DRAW_CALL_RE = re.compile(r"\b(?:hb::shared::text::)?(put_string|put_aligned_string|draw_text_aligned|draw_text)\s*\(")
OFFSET_RE = re.compile(r"^(.*?)\s*([+-])\s*(\d+)\s*$")


def find_draw_calls(src):
	calls = []
	for m in DRAW_CALL_RE.finditer(src):
		open_idx = m.end() - 1
		end = call_end(src, open_idx)
		if end < 0:
			continue
		args = split_args(src[open_idx + 1:end])
		calls.append((m.start(), end + 1, m.group(1), args))
	return calls


def is_colour_arg(a):
	return "GameColors" in a or "TextStyle" in a or "dialog_text" in a


def offset_form(a):
	"""(base, summed trailing +/- integer terms): 'sX + 35 - 1' -> ('sX', 34), 'sY' -> ('sY', 0)"""
	s = re.sub(r"\s+", "", a)
	m = re.search(r"((?:[+-]\d+)+)$", s)
	if m and m.start() > 0:
		return s[:m.start()], sum(int(t) for t in re.findall(r"[+-]\d+", m.group(1)))
	return s, 0


def idents(a):
	return sorted(re.findall(r"[A-Za-z_]\w*", a))


def arith_value(a):
	"""Value of an integer expression with every identifier read as 0; None when it holds anything else."""
	s = re.sub(r"[A-Za-z_]\w*", "0", a)
	if not re.fullmatch(r"[0-9+\-*()\s]+", s) or not re.search(r"[+\-]", s):
		return None
	try:
		return eval(s, {"__builtins__": {}}, {})
	except Exception:
		return None


def is_offset_pair(c1, c2):
	if c1[2] != c2[2]:
		return False
	a1 = [a for a in c1[3] if not is_colour_arg(a)]
	a2 = [a for a in c2[3] if not is_colour_arg(a)]
	if len(a1) != len(a2) or len(c1[3]) != len(c2[3]):
		return False
	differs = 0
	for x, y in zip(a1, a2):
		if re.sub(r"\s+", "", x) == re.sub(r"\s+", "", y):
			continue
		bx, kx = offset_form(x)
		by, ky = offset_form(y)
		if bx == by and abs(kx - ky) == 1:
			differs += 1
			continue
		# the same identifiers and arithmetic values within 1 once identifiers count as 0: a width that follows
		# the x, (sX + 240) - (sX + 25) against (sX + 240 + 1) - (sX + 25 + 1)
		vx, vy = arith_value(x), arith_value(y)
		if vx is not None and vy is not None and abs(vx - vy) <= 1 and idents(x) == idents(y) and idents(x):
			differs += 1
			continue
		# an arithmetic expression whose integers all shift by at most 1
		if re.search(r"[+\-*]", x) and re.search(r"[+\-*]", y):
			sx, sy = re.sub(r"\s+", "", x), re.sub(r"\s+", "", y)
			nx, ny = [int(n) for n in re.findall(r"\d+", sx)], [int(n) for n in re.findall(r"\d+", sy)]
			if re.sub(r"\d+", "#", sx) == re.sub(r"\d+", "#", sy) and len(nx) == len(ny) \
					and all(abs(p - q) <= 1 for p, q in zip(nx, ny)):
				differs += 1
				continue
		return False
	return differs > 0


def callee_name(stmt):
	m = re.search(r"([A-Za-z_][\w:]*)\s*\(", stmt)
	return m.group(1) if m else ""


def apply_edits(src, edits):
	out = src
	for start, end, rep, *_ in sorted(edits, key=lambda e: -e[0]):
		out = out[:start] + rep + out[end:]
	return out


def targets():
	return sorted(p for p in CLIENT.glob("dialog_box_*.cpp"))


def run_scan(mapping):
	per_file = {}
	for p in targets():
		reason = EXCLUDED_FILES.get(p.name)
		src, edits, skipped = analyse(p, mapping)
		per_file[p.name] = (src, edits, skipped, reason)
	return per_file


def report(per_file, mapping, title):
	lines = [f"=== {title}: {NAME}.py ===", f"Mappings: {len(mapping)}", f"Files scanned: {len(per_file)}", ""]
	by_map = {k: 0 for k in mapping.values()}
	by_kind = {}
	total_conv = 0
	files_changed = 0
	lines.append("--- Per-file details ---")
	for name, (src, edits, skipped, reason) in per_file.items():
		if not edits and not skipped:
			continue
		if reason:
			lines.append(f"{name}: EXCLUDED ({reason}); would otherwise convert {len(edits)}, skip {len(skipped)}")
			for e in edits:
				lines.append(f"  excluded L{e[5]}: {e[3]} -> {e[4]}")
			continue
		if edits:
			files_changed += 1
		lines.append(f"{name}: {len(edits)} converted, {len(skipped)} not converted")
		for e in edits:
			lines.append(f"  L{e[5]}: [{e[3]}] -> {e[4]}")
			by_map[e[4]] += 1
			by_kind[e[3]] = by_kind.get(e[3], 0) + 1
			total_conv += 1
		for ln, why, ctx in skipped:
			lines.append(f"  NOT L{ln}: {why} | {ctx}")
	lines.append("")
	lines.append("--- Unused entries (0 matches) ---")
	for tok, role in mapping.items():
		if by_map[role] == 0:
			lines.append(f"  GameColors::{tok} -> {role}  (no matches found)")
	lines.append("")
	lines.append("--- Summary ---")
	lines.append(f"Would change: {total_conv} sites across {files_changed} files")
	for role, n in sorted(by_map.items()):
		lines.append(f"  role {role}: {n}")
	for kind, n in sorted(by_kind.items()):
		lines.append(f"  form {kind}: {n}")
	skip_total = sum(len(v[2]) for v in per_file.values() if not v[3])
	exc_total = sum(len(v[1]) + len(v[2]) for v in per_file.values() if v[3])
	lines.append(f"Not converted (judgement): {skip_total} sites in processed files")
	reasons = {}
	for v in per_file.values():
		if v[3]:
			continue
		for _ln, why, _c in v[2]:
			reasons[why.split(" of ")[0] if why.startswith("argument") else why] = reasons.get(why.split(" of ")[0] if why.startswith("argument") else why, 0) + 1
	for why, n in sorted(reasons.items(), key=lambda x: -x[1]):
		lines.append(f"  {why}: {n}")
	lines.append(f"Matched sites in excluded files: {exc_total}")
	return lines


def verify(per_file, mapping):
	lines = [f"=== Verify: {NAME}.py ===", ""]
	problems = 0
	# duplicate targets are intended (none here); keyword check on role names
	for tok, role in mapping.items():
		if role in CPP_KEYWORDS:
			lines.append(f"[C++ KEYWORD] role {role} for {tok}")
			problems += 1
	roles_in_header = set()
	hdr = (CLIENT / "dialog_text_styles.h").read_text(encoding="utf-8", errors="replace")
	for r in set(mapping.values()):
		if not re.search(rf"\b{r}\b", hdr):
			lines.append(f"[MISSING ROLE] {r} is not in dialog_text_styles.h")
			problems += 1
	# every converted file must reach dialog_text_styles.h (via dialog_box.h) and not be outside client/
	for name, (src, edits, skipped, reason) in per_file.items():
		if reason or not edits:
			continue
		if '#include "dialog_box.h"' not in src and not any(
			f'#include "{h}"' in src for h in ("dialog_box.h", "dialog_text_styles.h")):
			# the dialog header usually pulls dialog_box.h in; check the matching .h
			h = CLIENT / (name[:-4] + ".h")
			htxt = h.read_text(encoding="utf-8", errors="replace") if h.exists() else ""
			if "dialog_box.h" not in htxt:
				lines.append(f"[INCLUDE] {name} does not reach dialog_box.h (needs dialog_text_styles.h)")
				problems += 1
	# shadowed role namespace / local names that would capture 'hb::client::dialog_text' lookups
	for name, (src, edits, skipped, reason) in per_file.items():
		if reason or not edits:
			continue
		if re.search(r"\bnamespace\s+hb\s*\{", src) and re.search(r"namespace\s+client\s*\{", src):
			lines.append(f"[SCOPE] {name} reopens namespace hb::client (check lookup)")
			problems += 1
	# Shared / sfml_engine must never be touched
	lines.append("Scope: only sources/client/dialog_box_*.cpp are read or written; shared/ and sfml_engine/ untouched.")
	# the result must still contain no half-converted token
	for name, (src, edits, skipped, reason) in per_file.items():
		if reason or not edits:
			continue
		out = apply_edits(src, edits)
		if out.count("(") - out.count(")") != src.count("(") - src.count(")"):
			lines.append(f"[PARENS] {name}: bracket balance changed by the edit")
			problems += 1
	lines.append("")
	lines.append(f"{len(mapping)} entries checked, {problems} problems")
	return lines, problems


def main():
	sys.stdout.reconfigure(encoding="utf-8", errors="replace")
	ap = argparse.ArgumentParser()
	ap.add_argument("--dry-run", action="store_true", help="Preview changes without modifying files")
	ap.add_argument("--verify", action="store_true", help="Scan for problems; no writes")
	ap.add_argument("--skip-verify", action="store_true", help="Apply without requiring a prior --verify")
	ap.add_argument("--include-white", action="store_true", help="also map UIWhite -> value")
	args = ap.parse_args()
	mapping = dict(MAP)
	if args.include_white:
		mapping.update(OPTIONAL_WHITE)
	LOG_DIR.mkdir(parents=True, exist_ok=True)
	per_file = run_scan(mapping)
	if args.verify:
		lines, problems = verify(per_file, mapping)
		(LOG_DIR / f"{NAME}_verify.log").write_text("\n".join(lines) + "\n", encoding="utf-8")
		print("\n".join(lines))
		return 1 if problems else 0
	if args.dry_run:
		lines = report(per_file, mapping, "Dry Run")
		(LOG_DIR / f"{NAME}_dry_run.log").write_text("\n".join(lines) + "\n", encoding="utf-8")
		print("\n".join(lines[-20:]))
		print(f"(full log: {LOG_DIR / (NAME + '_dry_run.log')})")
		return 0
	if not args.skip_verify and not (LOG_DIR / f"{NAME}_verify.log").exists():
		print("Refusing to apply: run --verify first (or --skip-verify)")
		return 2
	changed = 0
	for name, (src, edits, skipped, reason) in per_file.items():
		if reason or not edits:
			continue
		(CLIENT / name).write_bytes(apply_edits(src, edits).encode("latin-1"))
		changed += 1
	print(f"Applied: {sum(len(v[1]) for v in per_file.values() if not v[3])} sites in {changed} files")
	return 0


if __name__ == "__main__":
	sys.exit(main())
