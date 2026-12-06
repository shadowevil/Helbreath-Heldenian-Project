"""PreToolUse entry point for Bash|PowerShell|mcp__terminal__run_in_terminal|Monitor: rule P1, every
player-facing feature gets a blocking bot-support sub-task (d-175; see rules/execute/p1_bot_support.py and
hook-rules/p1-bot-support.md).

Fails open: any error exits 0 silently. Never blocks.
  default         LOG-ONLY: a ticket-CLI call that files or closes a feature ticket with no bot-support
                  sub-task appends one row to <root>/.claude/hooks/log/bot_support_hits.jsonl.
  --flag          also tells the agent (additionalContext), once per session and ticket/kind.
  CLAUDE_BOT_SUPPORT_GUARD=log   kill switch: log-only whatever the flags say.
  --hits-path=P / CLAUDE_BOT_SUPPORT_GUARD_HITS_PATH=P   write rows elsewhere (probes, tests).
  --self-test     run every rule's cases plus an end-to-end run (writes only under hooks/log/selftest_p1/).
"""
import json
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

try:
    from hooklib import output, paths  # noqa: E402
    from rules.execute import p1_bot_support as p1  # noqa: E402
except Exception:
    if __name__ == "__main__" and "--self-test" not in sys.argv[1:]:
        sys.exit(0)
    raise

HITS_ENV = "CLAUDE_BOT_SUPPORT_GUARD_HITS_PATH"
KILL_ENV = "CLAUDE_BOT_SUPPORT_GUARD"
READ_MAX = 200000


def read_text(path):
    """A small file's text, or None. Never raises."""
    try:
        if not path or os.path.getsize(path) > READ_MAX:
            return None
        with open(path, "rb") as fh:
            return fh.read().decode("utf-8", "replace")
    except Exception:
        return None


def pre_tool_context(message):
    """The PreToolUse JSON that shows `message` to the agent and lets the call run."""
    return json.dumps({"hookSpecificOutput": {"hookEventName": "PreToolUse",
                                              "additionalContext": output.ascii_text(message)}})


def evaluate(event, root=None, read_file=None):
    """The row for one PreToolUse event that files or closes a feature ticket without bot support, or None."""
    tin = event.get("tool_input") or {}
    cmd = tin.get("command") if isinstance(tin, dict) else None
    if not isinstance(cmd, str):
        return None
    root_dir = root or paths.project_root(event)
    cwd = paths.normalize(event.get("cwd") or root_dir)
    found = p1.classify(cmd, (event.get("tool_name") or "") == "PowerShell", cwd=cwd, root=root_dir,
                        read_file=read_file or read_text)
    row = p1.judge(found, bool(event.get("agent_id")))
    if not row:
        return None
    row.update(agent_id=event.get("agent_id") or "", agent_type=event.get("agent_type") or "",
               transcript=os.path.basename(str(event.get("transcript_path") or "")),
               excerpt=output.ascii_text(" ".join(cmd.split()))[:240])
    return row


def already_flagged(hits_path, session, row):
    for r in output.recent_rows(hits_path):
        if (r.get("flagged") and r.get("session") == session and r.get("kind") == row["kind"]
                and r.get("ticket") == row["ticket"] and r.get("summary") == row["summary"]):
            return True
    return False


def handle(event, argv, environ, root=None, read_file=None):
    """Run the hook for one event. Returns the stdout text (empty unless --flag). Never raises."""
    t0 = time.time()
    try:
        row = evaluate(event, root, read_file)
        if not row:
            return ""
        hits_path = None
        for a in argv:
            if a.startswith("--hits-path="):
                hits_path = a.split("=", 1)[1]
        root_dir = root or paths.project_root(event)
        hits_path = hits_path or environ.get(HITS_ENV) or os.path.join(
            root_dir, ".claude", "hooks", "log", "bot_support_hits.jsonl")
        session = event.get("session_id") or ""
        flag = ("--flag" in argv and environ.get(KILL_ENV, "").strip().lower() != "log"
                and not already_flagged(hits_path, session, row))
        row.update(tool=event.get("tool_name"), session=session, ts=time.strftime("%Y-%m-%dT%H:%M:%S"),
                   flagged=bool(flag), ms=int((time.time() - t0) * 1000))
        output.append_row(hits_path, row)
        return pre_tool_context(p1.message(row)) if flag else ""
    except Exception:
        return ""


def _ev(cmd, tool="Bash", agent_id=None):
    e = {"tool_name": tool, "session_id": "s", "cwd": "R", "transcript_path": "C:/t/x.jsonl",
         "tool_input": {"command": cmd}}
    if agent_id:
        e.update(agent_id=agent_id, agent_type="editor")
    return e


def e2e():
    """End-to-end through handle() under hooks/log/selftest_p1/, then through the real process."""
    import shutil
    import subprocess
    res = []
    base = os.path.join(HERE, "log", "selftest_p1")
    if os.path.exists(base):
        shutil.rmtree(base, ignore_errors=True)
    tdir = os.path.join(base, ".claude", "tickets")
    os.makedirs(tdir)
    with open(os.path.join(tdir, "tags.json"), "w", encoding="ascii") as fh:
        fh.write(json.dumps({"tags": {"9": {"name": "server"}, "12": {"name": "feature"}}}))
    with open(os.path.join(tdir, "HH-0102.json"), "w", encoding="ascii") as fh:
        fh.write(json.dumps({"summary": "Dye shop", "tags": [12, 9], "body": "dyes"}))
    hits = os.path.join(base, "hits.jsonl")
    b = base.replace("\\", "/")
    argv = ["--hits-path=" + hits]
    close = "python .claude/tools/tickets/tickets.py set HH-0102 --status done"
    try:
        ev = dict(_ev(close, agent_id="a1b2"), cwd=b)
        out = handle(ev, argv, {}, root=b)
        rows = output.recent_rows(hits)
        r = rows[-1] if rows else {}
        res.append(("e2e: subagent close logs, prints nothing", out == "" and len(rows) == 1 and r.get("subagent")
                    and r.get("rule") == "P1" and r.get("kind") == "close" and r.get("ticket") == "HH-0102"
                    and r.get("agent_id") == "a1b2" and r.get("transcript") == "x.jsonl" and not r.get("would_deny"),
                    repr(r)[:300]))
        out = handle(dict(ev, session_id="s2"), argv + ["--flag"], {}, root=b)
        res.append(("e2e: --flag tells the agent once", '"additionalContext"' in out and "d-175" in out
                    and handle(dict(ev, session_id="s2"), argv + ["--flag"], {}, root=b) == "", out[:200]))
        out = handle(dict(ev, session_id="s3"), argv + ["--flag"], {KILL_ENV: "log"}, root=b)
        res.append(("e2e: kill switch keeps it log-only", out == "", out[:200]))
        n = len(output.recent_rows(hits))
        res.append(("e2e: a list call logs nothing", handle(dict(ev, tool_input={
            "command": "python .claude/tools/tickets/tickets.py list --active"}), argv, {}, root=b) == ""
            and len(output.recent_rows(hits)) == n, ""))
        res.append(("e2e: no command, no row", handle({"tool_name": "Bash", "tool_input": {}}, argv, {}) == ""
                    and handle({"tool_input": {"command": 5}}, argv, {}) == "", ""))
        res.append(("e2e: malformed event fails open", handle(None, argv, {}) == "", ""))
        n = len(output.recent_rows(hits))
        p = subprocess.run([sys.executable, "-I", "-S", os.path.abspath(__file__), "--hits-path=" + hits],
                           input=json.dumps(dict(ev, session_id="s9")).encode("ascii"),
                           capture_output=True, timeout=20)
        res.append(("e2e: real process (python -I -S) logs and exits 0", p.returncode == 0 and p.stdout == b""
                    and len(output.recent_rows(hits)) == n + 1, (p.stderr or b"")[:200].decode("ascii", "replace")))
        p = subprocess.run([sys.executable, "-I", "-S", os.path.abspath(__file__)], input=b"not json",
                           capture_output=True, timeout=20)
        res.append(("e2e: real process, bad stdin exits 0", p.returncode == 0 and p.stdout == b"", ""))
    finally:
        shutil.rmtree(base, ignore_errors=True)
    return res


def self_test():
    from rules import all_rule_modules
    results = []
    for mod in all_rule_modules():
        if mod.RULE_ID != p1.RULE_ID:
            continue  # the other rules' entry points run their own cases
        for name, ok, detail in mod.run_self_test():
            results.append(("%s %s" % (mod.RULE_ID, name), ok, detail))
    results += e2e()
    bad = [r for r in results if not r[1]]
    for name, ok, detail in results:
        print(output.ascii_text("%s  %s%s" % ("PASS" if ok else "FAIL", name, ("  " + detail) if detail and not ok else "")))
    print("self-test: %d/%d passed" % (len(results) - len(bad), len(results)))
    return 0 if not bad else 1


def main():
    argv = sys.argv[1:]
    if "--self-test" in argv:
        return self_test()
    try:
        event = json.loads(sys.stdin.buffer.read().decode("utf-8", "replace") or "{}")
    except Exception:
        return 0
    if not isinstance(event, dict):
        return 0
    out = handle(event, argv, os.environ)
    if out:
        sys.stdout.write(out)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except SystemExit:
        raise
    except Exception:
        sys.exit(0)
