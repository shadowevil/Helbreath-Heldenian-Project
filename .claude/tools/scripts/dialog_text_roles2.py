"""HH-0151 / d-046 second pass: finish the dialog text roles in dialog_box_*.cpp.

Mode 2 (per-batch). Usage:
    python dialog_text_roles2.py --dry-run                      all target files, log only
    python dialog_text_roles2.py --verify                       sanity scan, no writes
    python dialog_text_roles2.py --apply --files a.cpp b.cpp    apply to one batch (<= 9 files)
    --include-item-upgrade  also process dialog_box_item_upgrade.cpp (default: left for the luminance decision)

Handles, on top of dialog_text_roles.py:
  - a colour that is a plain GameColors token or a simple  cond ? token : token  ternary, for put_string,
    put_aligned_string, draw_stat_value, draw_value (role argument) and TextStyle::from_color / with_highlight /
    with_shadow (-> hb::client::dialog_text::style(...));
  - adjacent offset pairs (fake bold or hand-made shadow): ONE draw is kept, the other deleted; the face colour
    decides the role (a colour outside the shadow set), special colours keep their colour with the drop shadow.
Not touched: anything it cannot parse (3-way ternaries, `auto color = ...`, unknown tokens, chains of 3 draws) -
listed in the log as NOT.
"""
import argparse
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dialog_text_roles as d  # noqa: E402

ROOT = d.ROOT
CLIENT = d.CLIENT
LOG_DIR = d.LOG_DIR
NAME = "dialog_text_roles2"
ROLE_NS = d.ROLE_NS
DT_NS = d.DT_NS

PLAIN = {
	"UILabel": "label", "UIMagicBlue": "body", "UIBlack": "value", "UIWhite": "value", "UINearWhite": "value",
	"UIDisabled": "disabled", "UIDisabledMed": "disabled", "UIMagicDisabled": "disabled",
	"UIWarningRed": "warning", "UIRed": "warning", "UIDarkRed": "warning", "UIOrange": "warning",
	"UIGreen": "positive", "UIDarkGreen": "positive", "UIModifiedStat": "positive",
	"UIMenuHighlight": "selected", "UIYellow": "selected", "UIPaleYellow": "selected",
}
# inside TextStyle::with_highlight / with_shadow (the old button and list-row styles)
HIGHLIGHT = {
	"UIMagicBlue": "button_hover", "BmpBtnNormal": "button", "BmpBtnHover": "button_hover", "BmpBtnActive": "disabled",
	"BmpBtnBlue": "button", "BmpBtnRed": "body", "BmpBtnFishRed": "value", "UIMagicDisabled": "disabled",
	"UINearWhite": "selected", "UILabel": "label",
}
# per-file overrides inside with_highlight
HIGHLIGHT_FILE = {
	"dialog_box_magic.cpp": {"UIMagicPurple": "warning"},
	"dialog_box_magic_shop.cpp": {"UIMagicPurple": "positive"},
}
SHADOWISH = {"UILabel", "UIBlack", "UIMagicBlue", "UIDisabled"}
EXCLUDED = {
	"dialog_box_commander.cpp": "map overlay, already light text with shadow",
	"dialog_box_constructor.cpp": "map overlay, already light text with shadow",
	"dialog_box_soldier.cpp": "map overlay, already light text with shadow",
	"dialog_box_hud_panel.cpp": "HUD bar art, not stone",
	"dialog_box_sys_menu.cpp": "converted by hand",
	"dialog_box_chat_history.cpp": "chat channel colours",
}
HELPERS = {"put_string", "put_aligned_string", "draw_stat_value", "draw_value"}
STYLE_FUNCS = ("from_color", "with_highlight", "with_shadow")
TOKEN = re.compile(r"^GameColors::(\w+)$")
TERNARY = re.compile(r"^(?P<cond>[^?]+?)\?\s*GameColors::(?P<a>\w+)\s*:\s*GameColors::(?P<b>\w+)\s*$", re.S)
STYLE_RE = re.compile(r"(?:hb::shared::text::)?TextStyle::(from_color|with_highlight|with_shadow)\s*\(")
CALL_RE = re.compile(r"\b(?:this->)?(put_string|put_aligned_string|draw_stat_value|draw_value|draw_text_aligned|draw_text)\s*\(")


def role_for(token, in_style, kind, fname):
	if in_style and kind in ("with_highlight", "with_shadow"):
		over = HIGHLIGHT_FILE.get(fname, {})
		if token in over:
			return over[token]
		if token in HIGHLIGHT:
			return HIGHLIGHT[token]
	return PLAIN.get(token)


def convert_expr(expr, in_style, kind, fname):
	"""Role expression text for a colour expression, or None."""
	e = expr.strip()
	m = TOKEN.match(e)
	if m:
		r = role_for(m.group(1), in_style, kind, fname)
		return f"{ROLE_NS}{r}" if r else None
	m = TERNARY.match(e)
	if m:
		a, b = m.group("a"), m.group("b")
		if a == "UIWhite" and b == "UIMagicBlue":
			ra, rb = "button_hover", "button"   # hover ? white : magic blue (a clickable entry)
		else:
			ra, rb = role_for(a, in_style, kind, fname), role_for(b, in_style, kind, fname)
		if ra and rb:
			return f"{m.group('cond').strip()} ? {ROLE_NS}{ra} : {ROLE_NS}{rb}"
	return None


def find_calls(src):
	calls = []
	for m in CALL_RE.finditer(src):
		open_idx = m.end() - 1
		end = d.call_end(src, open_idx)
		if end < 0:
			continue
		calls.append({"start": m.start(), "open": open_idx, "end": end + 1, "name": m.group(1),
			"args": d.split_args(src[open_idx + 1:end])})
	return calls


def colour_span(src, call):
	"""(start, end, kind, in_style) of the call's colour expression within src, or None."""
	name, args = call["name"], call["args"]
	body = src[call["open"] + 1:call["end"] - 1]
	if name in HELPERS:
		last = args[-1]
		pos = body.rfind(last)
		if pos < 0:
			return None
		s = call["open"] + 1 + pos
		return (s, s + len(last), "role", False)
	# draw_text / draw_text_aligned: the style argument
	for m in STYLE_RE.finditer(src, call["open"], call["end"]):
		po = m.end() - 1
		pe = d.call_end(src, po)
		return (m.start(), pe + 1, m.group(1), True, src[po + 1:pe])
	return None


def line_start(src, pos):
	return src.rfind("\n", 0, pos) + 1


def line_end(src, pos):
	i = src.find("\n", pos)
	return len(src) if i < 0 else i + 1


def analyse(path):
	fname = path.name
	src = path.read_bytes().decode("latin-1")
	line_of = lambda p: src.count("\n", 0, p) + 1
	calls = find_calls(src)

	def is_pair(x, y):
		# only draws on adjacent lines pair up (a fake bold or shadow copy sits right under its face)
		return line_of(y[0]) - line_of(x[1] - 1) <= 1 and d.is_offset_pair(x, y)

	edits = []     # (start, end, replacement, kind, line)
	notes = []     # (line, reason, ctx)
	consumed = []  # spans handled by pair collapse

	def ctx_of(p):
		return src[line_start(src, p):line_end(src, p)].strip()[:140]

	# ---- pairs
	text_calls = [c for c in calls if c["name"] in ("put_string", "put_aligned_string", "draw_text", "draw_text_aligned")]
	flagged = set()
	for i in range(len(text_calls) - 1):
		a, b = text_calls[i], text_calls[i + 1]
		if is_pair((a["start"], a["end"], a["name"], a["args"]), (b["start"], b["end"], b["name"], b["args"])):
			flagged.add(i)
			flagged.add(i + 1)
	i = 0
	while i < len(text_calls) - 1:
		a, b = text_calls[i], text_calls[i + 1]
		if not is_pair((a["start"], a["end"], a["name"], a["args"]), (b["start"], b["end"], b["name"], b["args"])):
			i += 1
			continue
		chain = (i > 0 and (i - 1) in flagged and is_pair(
			(text_calls[i - 1]["start"], text_calls[i - 1]["end"], text_calls[i - 1]["name"], text_calls[i - 1]["args"]),
			(a["start"], a["end"], a["name"], a["args"]))) or (i + 2 < len(text_calls) and is_pair(
			(b["start"], b["end"], b["name"], b["args"]),
			(text_calls[i + 2]["start"], text_calls[i + 2]["end"], text_calls[i + 2]["name"], text_calls[i + 2]["args"])))
		line = line_of(a["start"])
		if chain:
			notes.append((line, "pair chain of 3+ draws", ctx_of(a["start"])))
			i += 2
			continue
		sa, sb = colour_span(src, a), colour_span(src, b)
		ta = TOKEN.match(next((x for x in a["args"] if "GameColors::" in x), "") or "")
		# colour tokens of each call
		def tok(c, s):
			if s is None:
				return None
			text = src[s[0]:s[1]] if len(s) == 4 else src[s[0] + 0:s[1]]
			if len(s) == 5:
				e = s[4].strip()
			else:
				e = text.strip()
			m = TOKEN.match(e)
			return m.group(1) if m else None
		tka, tkb = tok(a, sa), tok(b, sb)
		if tka is None or tkb is None:
			notes.append((line, "pair with a non-token colour", ctx_of(a["start"])))
			i += 2
			continue
		if tka == tkb:
			face, drop = a, b
			face_tok, face_span = tka, sa
		elif tkb in SHADOWISH and tka not in SHADOWISH:
			face, drop, face_tok, face_span = a, b, tka, sa
		elif tka in SHADOWISH and tkb not in SHADOWISH:
			face, drop, face_tok, face_span = b, a, tkb, sb
		else:
			notes.append((line, f"pair with two face colours ({tka}/{tkb})", ctx_of(a["start"])))
			i += 2
			continue
		# the dropped statement must own its line
		ls, le = line_start(src, drop["start"]), line_end(src, drop["end"])
		stmt = src[ls:le].strip()
		if not re.match(r"^(?:hb::shared::text::|this->)?\w+\s*\(", stmt) or not stmt.endswith(";"):
			notes.append((line, "pair whose dropped draw shares its line (else / if)", ctx_of(drop["start"])))
			i += 2
			continue
		prev_lines = src[:ls].rstrip().splitlines()
		if drop is a and prev_lines and re.search(r"(\)|\belse)\s*$", prev_lines[-1].split("//")[0].rstrip()):
			notes.append((line, "pair whose first draw is an unbraced body", ctx_of(drop["start"])))
			i += 2
			continue
		kind = face_span[2]
		special = role_for(face_tok, face_span[3], kind, fname)
		if special is None:
			# a special colour: keep it, with the drop shadow
			if face["name"] in ("put_string", "put_aligned_string"):
				rep = f"hb::shared::text::TextStyle::with_drop_shadow(GameColors::{face_tok})"
				edits.append((face_span[0], face_span[1], rep, "pair-special", line_of(face["start"])))
			else:
				edits.append((face_span[0], face_span[1],
					f"hb::shared::text::TextStyle::with_drop_shadow(GameColors::{face_tok})", "pair-special", line_of(face["start"])))
		else:
			role = f"{ROLE_NS}{special}"
			if face["name"] in HELPERS:
				edits.append((face_span[0], face_span[1], role, "pair", line_of(face["start"])))
			else:
				edits.append((face_span[0], face_span[1], f"{DT_NS}style({role})", "pair", line_of(face["start"])))
		edits.append((ls, le, "", "pair-drop", line_of(drop["start"])))
		consumed.append((a["start"], a["end"]))
		consumed.append((b["start"], b["end"]))
		i += 2

	def is_consumed(p):
		return any(s <= p < e for s, e in consumed)

	# ---- single colours
	for c in calls:
		if is_consumed(c["start"]):
			continue
		sp = colour_span(src, c)
		if sp is None:
			continue
		line = line_of(c["start"])
		if sp[2] == "role":
			expr = src[sp[0]:sp[1]]
			if "GameColors::" not in expr:
				continue
			r = convert_expr(expr, False, "role", fname)
			if r is None:
				notes.append((line, "colour expression not converted", ctx_of(c["start"])))
			else:
				edits.append((sp[0], sp[1], r, "role", line))
		else:
			inner = sp[4]
			if "GameColors::" not in inner:
				continue
			r = convert_expr(inner, True, sp[2], fname)
			if r is None:
				notes.append((line, f"{sp[2]} colour not converted", ctx_of(c["start"])))
			else:
				edits.append((sp[0], sp[1], f"{DT_NS}style({r})", "style", line))
	# leftovers: GameColors tokens that no edit touched (auto color, special colours)
	touched = [(e[0], e[1]) for e in edits]
	for m in re.finditer(r"GameColors::(\w+)", src):
		if any(s <= m.start() < e for s, e in touched) or is_consumed(m.start()):
			continue
		if any(f"GameColors::{m.group(1)}" in x for x in ()):
			continue
		if m.group(1) in ("UIItemName_Special",):
			notes.append((line_of(m.start()), "special colour kept", ctx_of(m.start())))
	return src, edits, notes


def apply_edits(src, edits):
	out = src
	for start, end, rep, *_ in sorted(edits, key=lambda e: -e[0]):
		out = out[:start] + rep + out[end:]
	return out


def targets(include_item_upgrade):
	t = []
	for p in sorted(CLIENT.glob("dialog_box_*.cpp")):
		if p.name in EXCLUDED:
			continue
		if p.name == "dialog_box_item_upgrade.cpp" and not include_item_upgrade:
			continue
		t.append(p)
	return t


def main():
	sys.stdout.reconfigure(encoding="utf-8", errors="replace")
	ap = argparse.ArgumentParser()
	ap.add_argument("--dry-run", action="store_true")
	ap.add_argument("--verify", action="store_true")
	ap.add_argument("--apply", action="store_true")
	ap.add_argument("--files", nargs="*", default=None)
	ap.add_argument("--include-item-upgrade", action="store_true")
	args = ap.parse_args()
	LOG_DIR.mkdir(parents=True, exist_ok=True)
	per = {}
	for p in targets(args.include_item_upgrade):
		per[p.name] = analyse(p)
	if args.verify:
		lines = [f"=== Verify: {NAME}.py ==="]
		problems = 0
		for name, (src, edits, notes) in per.items():
			out = apply_edits(src, edits)
			if out.count("(") - out.count(")") != src.count("(") - src.count(")"):
				lines.append(f"[PARENS] {name}")
				problems += 1
			# overlapping edits
			spans = sorted((e[0], e[1]) for e in edits)
			for (a0, a1), (b0, b1) in zip(spans, spans[1:]):
				if b0 < a1:
					lines.append(f"[OVERLAP] {name} at {b0}")
					problems += 1
		lines.append(f"{len(per)} files checked, {problems} problems")
		(LOG_DIR / f"{NAME}_verify.log").write_text("\n".join(lines) + "\n", encoding="utf-8")
		print("\n".join(lines))
		return 1 if problems else 0
	lines = [f"=== {'Apply' if args.apply else 'Dry Run'}: {NAME}.py ==="]
	tot = {}
	for name, (src, edits, notes) in per.items():
		if args.files is not None and name not in args.files:
			continue
		if not edits and not notes:
			continue
		lines.append(f"{name}: {len(edits)} edits, {len(notes)} noted")
		for e in sorted(edits, key=lambda e: e[0]):
			lines.append(f"  L{e[4]}: {e[3]}")
			tot[e[3]] = tot.get(e[3], 0) + 1
		for ln, why, ctx in notes:
			lines.append(f"  NOT L{ln}: {why} | {ctx}")
	lines.append("--- Summary ---")
	for k, v in sorted(tot.items()):
		lines.append(f"  {k}: {v}")
	log = LOG_DIR / f"{NAME}_{'apply' if args.apply else 'dry_run'}.log"
	log.write_text("\n".join(lines) + "\n", encoding="utf-8")
	print("\n".join(lines[-12:]))
	if args.apply:
		if args.files is None or len(args.files) > 9:
			print("Refusing: --apply needs --files with at most 9 files")
			return 2
		n = 0
		for name in args.files:
			src, edits, notes = per[name]
			if edits:
				(CLIENT / name).write_bytes(apply_edits(src, edits).encode("latin-1"))
				n += len(edits)
		print(f"Applied {n} edits")
	return 0


if __name__ == "__main__":
	sys.exit(main())
