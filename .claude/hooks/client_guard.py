"""PreToolUse entry point for Bash|PowerShell|mcp__terminal__run_in_terminal|Monitor: rule M1, never launch a
game client fullscreen (see rules/execute/m1_client_windowed.py and hook-rules/m1-client-windowed.md).

Fails open: any error exits 0 silently.
  default         LOG-ONLY: a risky client launch appends one row to <root>/.claude/hooks/log/client_hits.jsonl
                  and prints nothing, so the call goes ahead untouched.
  --deny          (not wired; the user's call) deny a would-deny call with the rule's message.
  CLAUDE_CLIENT_GUARD=log   kill switch: log-only whatever the flags say.
  --hits-path=P / CLAUDE_CLIENT_GUARD_HITS_PATH=P   write rows elsewhere (probes, tests).
  --self-test     run every rule's cases plus an end-to-end run (writes only under hooks/log/selftest_m1/).
"""
import json
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

try:
    from hooklib import output, paths  # noqa: E402
    from rules.execute import m1_client_windowed as m1  # noqa: E402
except Exception:
    if __name__ == "__main__" and "--self-test" not in sys.argv[1:]:
        sys.exit(0)
    raise

HITS_ENV = "CLAUDE_CLIENT_GUARD_HITS_PATH"
KILL_ENV = "CLAUDE_CLIENT_GUARD"
SCRIPT_MAX_BYTES = 256 * 1024


def read_text(path):
    """A small file's text, or None. Never raises. settings.json is read as UTF-8 (BOM tolerated by the rule)."""
    try:
        if not path or os.path.getsize(path) > SCRIPT_MAX_BYTES:
            return None
        with open(path, "rb") as fh:
            return fh.read().decode("utf-8", "replace")
    except Exception:
        return None


def read_script(path, root):
    """A script's text when it lies under the project root, else None."""
    if not path or paths.rel_to_root(path, root) is None:
        return None
    return read_text(path)


def evaluate(event, root=None, read_file=None, read_script_fn=None):
    """The row for one PreToolUse event that launches a risky client, or None. Never writes."""
    tin = event.get("tool_input") or {}
    cmd = tin.get("command") if isinstance(tin, dict) else None
    if not isinstance(cmd, str):
        return None
    root_dir = root or paths.project_root(event)
    cwd = paths.normalize(event.get("cwd") or root_dir)
    cls = m1.classify(cmd, (event.get("tool_name") or "") == "PowerShell", cwd=cwd, root=root_dir,
                      read_file=read_file or read_text,
                      read_script=read_script_fn or (lambda p: read_script(p, root_dir)))
    row = m1.judge(cls, bool(event.get("agent_id")))
    if not row:
        return None
    row.update(agent_id=event.get("agent_id") or "", agent_type=event.get("agent_type") or "",
               transcript=os.path.basename(str(event.get("transcript_path") or "")),
               launches=cls["launches"][:4], excerpt=output.ascii_text(" ".join(cmd.split()))[:240])
    return row


def handle(event, argv, environ, root=None, read_file=None, read_script_fn=None):
    """Run the hook for one event. Returns the stdout text (empty unless --deny). Never raises."""
    t0 = time.time()
    try:
        row = evaluate(event, root, read_file, read_script_fn)
        if not row:
            return ""
        hits_path = None
        for a in argv:
            if a.startswith("--hits-path="):
                hits_path = a.split("=", 1)[1]
        root_dir = root or paths.project_root(event)
        hits_path = hits_path or environ.get(HITS_ENV) or os.path.join(
            root_dir, ".claude", "hooks", "log", "client_hits.jsonl")
        deny = "--deny" in argv and environ.get(KILL_ENV, "").strip().lower() != "log" and row["would_deny"]
        row.update(tool=event.get("tool_name"), session=event.get("session_id") or "",
                   ts=time.strftime("%Y-%m-%dT%H:%M:%S"), denied=bool(deny), ms=int((time.time() - t0) * 1000))
        output.append_row(hits_path, row)
        return output.pre_tool_deny(m1.message(row)) if deny else ""
    except Exception:
        return ""


def _ev(cmd, tool="PowerShell", agent_id=None):
    e = {"tool_name": tool, "session_id": "s", "cwd": "C:/proj", "transcript_path": "C:/t/x.jsonl",
         "tool_input": {"command": cmd}}
    if agent_id:
        e.update(agent_id=agent_id, agent_type="tester")
    return e


def e2e():
    """End-to-end through handle() under hooks/log/selftest_m1/, then the same through the real process."""
    import shutil
    import subprocess
    res = []
    base = os.path.join(HERE, "log", "selftest_m1")
    if os.path.exists(base):
        shutil.rmtree(base, ignore_errors=True)
    os.makedirs(os.path.join(base, "good"))
    os.makedirs(os.path.join(base, "bad"))
    with open(os.path.join(base, "good", "settings.json"), "w", encoding="utf-8") as fh:
        fh.write(json.dumps({"display": {"windowMode": "windowed"}}))
    with open(os.path.join(base, "bad", "settings.json"), "w", encoding="utf-8") as fh:
        fh.write(json.dumps({"display": {"windowMode": "exclusive_fullscreen"}}))
    hits = os.path.join(base, "hits.jsonl")
    argv = ["--hits-path=" + hits]
    b = base.replace("\\", "/")

    def launch(d):
        return 'Start-Process -FilePath "%s/%s/Game_x64_win.exe" -WorkingDirectory "%s/%s"' % (b, d, b, d)
    try:
        out = handle(_ev(launch("bad"), agent_id="a1b2"), argv, {}, root="C:/proj")
        rows = output.recent_rows(hits)
        r = rows[-1] if rows else {}
        res.append(("e2e: subagent fullscreen launch logs, prints nothing", out == "" and len(rows) == 1 and r.get("subagent")
                    and r.get("rule") == "M1" and r.get("status") == "not_windowed" and r.get("agent_id") == "a1b2"
                    and r.get("transcript") == "x.jsonl", repr(r)[:300]))
        out = handle(_ev(launch("good")), argv, {}, root="C:/proj")
        res.append(("e2e: windowed launch logs nothing", out == "" and len(output.recent_rows(hits)) == 1, ""))
        out = handle(_ev(launch("bad")), argv + ["--deny"], {}, root="C:/proj")
        res.append(("e2e: --deny emits a deny naming tester_settings.py", '"permissionDecision": "deny"' in out
                    and "tester_settings.py" in out, out[:200]))
        out = handle(_ev(launch("bad")), argv + ["--deny"], {KILL_ENV: "log"}, root="C:/proj")
        res.append(("e2e: kill switch keeps it log-only", out == "", out[:200]))
        out = handle(_ev('Start-Process -FilePath "$env:X\\Game_x64_win.exe" -WorkingDirectory "$env:X"'), argv + ["--deny"], {}, root="C:/proj")
        res.append(("e2e: unresolved logs but is never denied", out == "" and output.recent_rows(hits)[-1].get("status") == "cwd_unresolved"
                    and not output.recent_rows(hits)[-1].get("would_deny"), out[:200]))
        res.append(("e2e: no command, no row", handle({"tool_name": "Bash", "tool_input": {}}, argv, {}) == ""
                    and handle({"tool_input": {"command": 5}}, argv, {}) == "", ""))
        res.append(("e2e: malformed event fails open", handle(None, argv, {}) == "", ""))
        n = len(output.recent_rows(hits))
        ev = _ev("cd %s/bad && ./Game_x64_win.exe" % b, tool="Bash")
        p = subprocess.run([sys.executable, "-I", "-S", os.path.abspath(__file__), "--hits-path=" + hits],
                           input=json.dumps(ev).encode("ascii"), capture_output=True, timeout=20)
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
