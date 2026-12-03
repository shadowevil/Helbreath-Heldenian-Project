"""PreToolUse entry point for Bash|PowerShell|mcp__terminal__run_in_terminal|Monitor: rule S1, only
the coordinator runs a game server, one at a time (see rules/execute/s1_one_server_coordinator.py,
hooklib/procs.py and hook-rules/s1-one-server.md).

Fails open: any error exits 0 silently.
  default         LOG-ONLY: a launch match appends one row to <root>/.claude/hooks/log/server_hits.jsonl
                  and prints nothing, so the call goes ahead untouched.
  --deny          (not wired; the user's call) deny a would-deny call with the rule's message.
  CLAUDE_SERVER_GUARD=log   kill switch: log-only whatever the flags say.
  --hits-path=P / CLAUDE_SERVER_GUARD_HITS_PATH=P   write rows elsewhere (probes, tests).
  --self-test     run every rule's cases plus an end-to-end run (writes only under hooks/log/selftest_s1/).
"""
import json
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

try:
    from hooklib import output, paths, procs  # noqa: E402
    from rules.execute import s1_one_server_coordinator as s1  # noqa: E402
except Exception:
    if __name__ == "__main__" and "--self-test" not in sys.argv[1:]:
        sys.exit(0)
    raise

HITS_ENV = "CLAUDE_SERVER_GUARD_HITS_PATH"
KILL_ENV = "CLAUDE_SERVER_GUARD"
PROCESS_NAMES = ("server.exe", "helbreathserver", "helbreathserver.exe")


SCRIPT_MAX_BYTES = 256 * 1024


def read_script(path, root):
    """A script's text when it lies under the project root and is small, else None. Never raises."""
    try:
        if not path or paths.rel_to_root(path, root) is None:
            return None
        if os.path.getsize(path) > SCRIPT_MAX_BYTES:
            return None
        with open(path, "rb") as fh:
            return fh.read().decode("utf-8", "replace")
    except Exception:
        return None


def evaluate(event, root=None, procs_fn=None):
    """The row for one PreToolUse event that starts a server, or None. Reads the process table
    only for a main-session launch; never writes."""
    tin = event.get("tool_input") or {}
    cmd = tin.get("command") if isinstance(tin, dict) else None
    if not isinstance(cmd, str):
        return None
    root = root or paths.project_root(event)
    cls = s1.classify(cmd, (event.get("tool_name") or "") == "PowerShell",
                      read_script=lambda p: read_script(p, root), cwd=event.get("cwd") or root)
    if not cls:
        return None
    agent_id = event.get("agent_id") or ""
    subagent = bool(agent_id)
    running = None
    unknown = []
    if not subagent and cls["best"] in (s1.HIGH, s1.MEDIUM):
        found = (procs_fn or procs.by_image)(PROCESS_NAMES)
        running, unknown = procs.under_root(found, root)
    row = s1.judge(cls, subagent, running)
    row.update(agent_id=agent_id, agent_type=event.get("agent_type") or "",
               transcript=os.path.basename(str(event.get("transcript_path") or "")),
               unknown_path_pids=[p for p, _ in unknown][:5],
               findings=cls["findings"], excerpt=output.ascii_text(" ".join(cmd.split()))[:240])
    return row


def handle(event, argv, environ, root=None, procs_fn=None):
    """Run the hook for one event. Returns the stdout text (empty unless --deny). Never raises."""
    t0 = time.time()
    try:
        row = evaluate(event, root, procs_fn)
        if not row:
            return ""
        hits_path = None
        for a in argv:
            if a.startswith("--hits-path="):
                hits_path = a.split("=", 1)[1]
        root_dir = root or paths.project_root(event)
        hits_path = hits_path or environ.get(HITS_ENV) or os.path.join(
            root_dir, ".claude", "hooks", "log", "server_hits.jsonl")
        deny = ("--deny" in argv and environ.get(KILL_ENV, "").strip().lower() != "log"
                and row["would_deny"])
        row.update(tool=event.get("tool_name"), session=event.get("session_id") or "",
                   ts=time.strftime("%Y-%m-%dT%H:%M:%S"), denied=bool(deny),
                   ms=int((time.time() - t0) * 1000))
        output.append_row(hits_path, row)
        return output.pre_tool_deny(s1.message(row)) if deny else ""
    except Exception:
        return ""


def self_test():
    from hooklib import s1_selftest
    from rules import all_rule_modules
    results = []
    for mod in all_rule_modules():
        for name, ok, detail in mod.run_self_test():
            results.append(("%s %s" % (mod.RULE_ID, name), ok, detail))
    results += s1_selftest.run(HERE, handle, KILL_ENV)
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
