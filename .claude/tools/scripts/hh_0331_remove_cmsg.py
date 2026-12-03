"""HH-0331: replace the CMsg-based text lists with std::string arrays in client sources.

Rewrites the regular sites of m_msg_text_list, m_msg_text_list2 and m_game_msg_list:
  R1  LIST[i] = std::make_unique<CMsg>(0, EXPR, 0);  ->  LIST[i] = EXPR';
      (EXPR' drops ->m_pMsg and a trailing .c_str())
  R2  if (LIST[i] != 0) <newline> LIST[i].reset();    ->  LIST[i].clear();
  R3  LIST[i] != 0 / != nullptr                        ->  !LIST[i].empty()
      LIST[i] == 0 / == nullptr                        ->  LIST[i].empty()
      bare `if (LIST[n])` / `&& LIST[n]` condition     ->  !LIST[n].empty()
  R4  LIST[i]->m_pMsg                                  ->  LIST[i].c_str()

Chat (chat_manager, chat history, hotkeys), headers, quest_manager and m_agree_msg_text_list are
hand-edited. Files are read and written as bytes so CRLF survives.

Usage: --dry-run, then --verify, then apply (no flag). Apply refuses without a verify log unless
--skip-verify is given.
"""

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(r"C:\Users\ShadowEvil\source\Helbreath-Heldenian-Project")
CLIENT = ROOT / "sources" / "client"
LOG_DIR = ROOT / ".claude" / "scratch" / "tools" / "bulk"
NAME = "hh_0331_remove_cmsg"
DRY_LOG = LOG_DIR / f"{NAME}_dry_run.log"
VERIFY_LOG = LOG_DIR / f"{NAME}_verify.log"

FILES = [
	"game.cpp",
	"dialog_box_commander.cpp",
	"dialog_box_constructor.cpp",
	"dialog_box_soldier.cpp",
	"dialog_box_npc_talk.cpp",
	"dialog_box_text.cpp",
	"network_messages_combat.cpp",
	"network_messages_crusade.cpp",
	"screen_on_game.cpp",
]

# Measured 2026-11-29: make_unique<CMsg> writes in game.cpp (128 game-msg copies, 43 literals,
# 5 NPC_TALK_HANDLER, 2 line, 11 temp, 16 text, 2 token).
EXPECTED_R1 = {"game.cpp": 207}

PREFIX = r"(?:[A-Za-z_]\w*(?:\(\))?->)*"
LIST = PREFIX + r"(?:m_msg_text_list2?|m_game_msg_list)\[[^\]\r\n]*\]"

R1 = re.compile(r"(" + LIST + r") = std::make_unique<CMsg>\(0, ([^?;\r\n]*?), 0\);")
R2 = re.compile(r"([ \t]*)if \((" + LIST + r") != 0\)\r?\n[ \t]*\2\.reset\(\);")
R3_NE = re.compile(r"(" + LIST + r") != (?:0|nullptr)\b")
R3_EQ = re.compile(r"(" + LIST + r") == (?:0|nullptr)\b")
R3_BARE = re.compile(r"(if \(|&& )(" + LIST + r")(?=\)| &&)")
R4 = re.compile(r"(" + LIST + r")->m_pMsg\b")

PRINTF = re.compile(r"(snprintf|sprintf|printf|wsprintf)\(")


def r1_expr(expr):
	expr = re.sub(r"->m_pMsg\b", "", expr)
	expr = re.sub(r"\.c_str\(\)$", "", expr)
	return expr


def line_of(text, pos):
	return text.count("\n", 0, pos) + 1


def transform(text, log):
	"""Returns (new_text, counts) and appends one log line per replacement."""
	counts = {"R1": 0, "R2": 0, "R3": 0, "R4": 0}

	def sub(rx, key, repl_fn, src):
		out = []
		last = 0
		for m in rx.finditer(src):
			new = repl_fn(m)
			log.append(f"  {key} L{line_of(src, m.start())}: {m.group(0).strip()} -> {new.strip()}")
			out.append(src[last:m.start()])
			out.append(new)
			last = m.end()
			counts[key] += 1
		out.append(src[last:])
		return "".join(out)

	text = sub(R1, "R1", lambda m: f"{m.group(1)} = {r1_expr(m.group(2))};", text)
	text = sub(R2, "R2", lambda m: f"{m.group(1)}{m.group(2)}.clear();", text)
	text = sub(R3_NE, "R3", lambda m: f"!{m.group(1)}.empty()", text)
	text = sub(R3_EQ, "R3", lambda m: f"{m.group(1)}.empty()", text)
	text = sub(R3_BARE, "R3", lambda m: f"{m.group(1)}!{m.group(2)}.empty()", text)
	text = sub(R4, "R4", lambda m: f"{m.group(1)}.c_str()", text)
	return text, counts


def load(name):
	return (CLIENT / name).read_bytes().decode("utf-8")


def run(write):
	LOG_DIR.mkdir(parents=True, exist_ok=True)
	log = [f"=== {'Apply' if write else 'Dry Run'}: {NAME}.py ===", f"Files scanned: {len(FILES)}", ""]
	totals = {"R1": 0, "R2": 0, "R3": 0, "R4": 0}
	failed = False
	results = {}
	for name in FILES:
		src = load(name)
		file_log = []
		new, counts = transform(src, file_log)
		results[name] = (src, new)
		log.append(f"{name}: {sum(counts.values())} replacements {counts}")
		log.extend(file_log)
		for k, v in counts.items():
			totals[k] += v
		want = EXPECTED_R1.get(name)
		if want is not None and counts["R1"] != want:
			log.append(f"  ERROR: R1 count {counts['R1']} != expected {want}")
			failed = True
		residue = [i + 1 for i, l in enumerate(new.split("\n")) if re.search(r"\bCMsg\b|m_pMsg\b", l)]
		if residue:
			log.append(f"  RESIDUE (hand-edit) at lines {residue}")
	log += ["", "--- Unused rules ---"]
	log += [f"  {k}: no matches" for k, v in totals.items() if v == 0] or ["  none"]
	log += ["", "--- Summary ---", f"Replacements: {totals} total {sum(totals.values())}"]
	if failed:
		log.append("REFUSED: expected counts not met; nothing written.")
	elif write:
		for name, (src, new) in results.items():
			if new != src:
				(CLIENT / name).write_bytes(new.encode("utf-8"))
		log.append("Written.")
	text = "\n".join(log) + "\n"
	(DRY_LOG if not write else LOG_DIR / f"{NAME}_apply.log").write_text(text, encoding="utf-8")
	summary = [l for l in log if not l.startswith("  R")]
	print("\n".join(summary))
	return 1 if failed else 0


def run_verify():
	LOG_DIR.mkdir(parents=True, exist_ok=True)
	log = [f"=== Verify: {NAME}.py ===", ""]
	issues = 0
	# Collision scan: the member names must not exist outside the client.
	for scope in ("dependencies/shared", "sfml_engine", "server"):
		for p in (ROOT / "sources" / scope).rglob("*"):
			if p.suffix not in (".h", ".cpp"):
				continue
			t = p.read_text(encoding="utf-8", errors="replace")
			for i, l in enumerate(t.splitlines(), 1):
				if re.search(r"\b(m_msg_text_list2?|m_game_msg_list)\b", l):
					log.append(f"[OUT OF SCOPE] {p.relative_to(ROOT)}:{i}: {l.strip()}")
					issues += 1
	# Post-transform checks: printf-family args and leftovers.
	for name in FILES:
		new, _ = transform(load(name), [])
		for i, l in enumerate(new.split("\n"), 1):
			if PRINTF.search(l) and re.search(LIST + r"(?!\.c_str\(\)|\.empty\(\))", l):
				log.append(f"[PRINTF ARG] {name}:{i}: {l.strip()}")
				issues += 1
			if re.search(LIST + r"\s*(?:[!=]=|->)", l):
				log.append(f"[LEFTOVER] {name}:{i}: {l.strip()}")
				issues += 1
			if re.search(r"\bCMsg\b|m_pMsg\b", l):
				log.append(f"[HAND-EDIT] {name}:{i}: {l.strip()}")
	log += ["", f"--- Result: {issues} issue(s) ---"]
	VERIFY_LOG.write_text("\n".join(log) + "\n", encoding="utf-8")
	print("\n".join(log))
	return 1 if issues else 0


def main():
	parser = argparse.ArgumentParser()
	parser.add_argument("--dry-run", action="store_true", help="Preview changes without modifying files")
	parser.add_argument("--verify", action="store_true", help="Scan for collisions and unsafe leftovers")
	parser.add_argument("--skip-verify", action="store_true", help="Apply without requiring prior --verify")
	args = parser.parse_args()
	if args.verify:
		return run_verify()
	if args.dry_run:
		return run(write=False)
	if not args.skip_verify and not VERIFY_LOG.exists():
		print("Refusing: run --verify first.")
		return 1
	return run(write=True)


if __name__ == "__main__":
	sys.exit(main())
