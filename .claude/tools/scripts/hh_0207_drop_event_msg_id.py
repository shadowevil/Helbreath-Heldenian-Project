"""HH-0207 E5 (Mode 2): drop the msg_id argument from every send_event_to_near_client_type_a call.

MsgId::EventMotion and MsgId::EventLog leave the wire in E5 (d-049); the adapter keys on msg_type alone (Confirm and
Reject do not collide with the Type:: actions). This touches about 94 call sites in 16 server files with one exact
pattern, so a script is appropriate: the edit is a mechanical token removal, identical at every site.

Removes `[hb::shared::net::|shared_net::]MsgId::EventMotion,<ws>` and the EventLog twin. entity_stream.cpp, the
adapter's declaration and definition are edited by hand, not here. Bytes outside the match (CRLF, BOM) are kept.

  python hh_0207_drop_event_msg_id.py --dry-run   preview, log to .claude/scratch/tools/bulk/
  python hh_0207_drop_event_msg_id.py --verify    check call counts and leftovers
  python hh_0207_drop_event_msg_id.py             apply (guards the files with bak.py first)
"""

import argparse
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(r"C:\Users\ShadowEvil\source\Helbreath-Heldenian-Project")
SERVER = ROOT / "sources" / "server"
LOG_DIR = ROOT / ".claude" / "scratch" / "tools" / "bulk"
NAME = "hh_0207_drop_event_msg_id"
EXCLUDE = {"entity_stream.cpp", "entity_stream.h"}

PATTERN = re.compile(r"(?<![\w:])(?:hb::shared::net::|shared_net::)?MsgId::Event(?:Motion|Log)\s*,\s*")
LEFTOVER = re.compile(r"MsgId::Event(?:Motion|Log)\b")
CALL = re.compile(r"\bsend_event_to_near_client_type_a\s*\(")
DECL = re.compile(r"void\s+(?:CGame::)?send_event_to_near_client_type_a\s*\(")


def files():
    for path in sorted(SERVER.rglob("*")):
        if path.suffix in (".cpp", ".h") and path.name not in EXCLUDE:
            text = path.read_bytes().decode("utf-8")
            if PATTERN.search(text):
                yield path, text


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def plan():
    changes = []
    for path, text in files():
        new, count = PATTERN.subn("", text)
        changes.append((path, text, new, count))
    return changes


def write_log(kind, lines):
    LOG_DIR.mkdir(parents=True, exist_ok=True)
    log = LOG_DIR / f"{NAME}_{kind}.log"
    log.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return log


def run_dry_run():
    lines = [f"=== Dry Run: {NAME}.py ==="]
    total = 0
    for path, text, new, count in plan():
        total += count
        lines.append(f"{path.relative_to(ROOT)}: {count} replacements")
        for no, line in enumerate(text.splitlines(), 1):
            if PATTERN.search(line) or re.search(r"MsgId::Event(?:Motion|Log),\s*$", line):
                lines.append(f"  L{no}: {line.strip()}")
    lines.append("--- Summary ---")
    lines.append(f"Would change: {total} replacements")
    log = write_log("dry_run", lines)
    print(f"dry run: {total} replacements; log {log}")
    return 0


def run_verify():
    lines = [f"=== Verify: {NAME}.py ==="]
    problems = 0
    for path, text, new, count in plan():
        code = strip_comments(text)
        calls = len(CALL.findall(code)) - len(DECL.findall(code))
        code_matches = len(PATTERN.findall(code))
        if calls != code_matches:
            problems += 1
            lines.append(f"[COUNT] {path.relative_to(ROOT)}: {calls} calls, {code_matches} msg_id arguments")
        if LEFTOVER.search(new):
            problems += 1
            lines.append(f"[LEFTOVER] {path.relative_to(ROOT)} still names MsgId::EventMotion/EventLog")
    for scope in ("client", "dependencies"):
        for path in sorted((ROOT / "sources" / scope).rglob("*")):
            if path.suffix in (".cpp", ".h") and LEFTOVER.search(path.read_bytes().decode("utf-8", "replace")):
                lines.append(f"[OUT OF SCOPE, hand edit] {path.relative_to(ROOT)}")
    lines.append(f"--- {problems} problem(s) ---")
    log = write_log("verify", lines)
    print(f"verify: {problems} problem(s); log {log}")
    return 1 if problems else 0


def run_apply(skip_verify):
    if not skip_verify and not (LOG_DIR / f"{NAME}_verify.log").exists():
        print("refused: run --verify first")
        return 1
    changes = [c for c in plan() if c[3]]
    if not changes:
        print("nothing to change")
        return 0
    guard = [sys.executable, str(ROOT / ".claude" / "tools" / "bak.py"), "guard"] + [str(c[0]) for c in changes]
    result = subprocess.run(guard, cwd=ROOT, capture_output=True, text=True)
    print(result.stdout.strip())
    if result.returncode != 0:
        print("refused: bak.py guard failed")
        print(result.stderr.strip())
        return 1
    total = 0
    for path, _text, new, count in changes:
        path.write_bytes(new.encode("utf-8"))
        total += count
    print(f"applied: {total} replacements in {len(changes)} files")
    return 0


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("--verify", action="store_true")
    parser.add_argument("--skip-verify", action="store_true")
    args = parser.parse_args()
    if args.verify:
        return run_verify()
    if args.dry_run:
        return run_dry_run()
    return run_apply(args.skip_verify)


if __name__ == "__main__":
    sys.exit(main())
