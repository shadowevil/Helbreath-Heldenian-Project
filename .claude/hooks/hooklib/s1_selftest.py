"""End-to-end self-test for rule S1 under hooks/log/selftest_s1/ (removed afterwards).
run(hooks_dir, handle, kill_env) -> [(name, ok, detail)]. Process lists are injected: nothing here
starts or looks for a real server, and the only subprocess is the hook itself."""
import json
import os
import shutil
import subprocess
import sys

from hooklib import output, procs

ROOT = "C:/proj"
LAUNCH = r"""$p=Start-Process -FilePath "C:\proj\.claude\scratch\editor\x\srv\Server.exe" -PassThru"""


def _ev(cmd=LAUNCH, tool="PowerShell", agent_id=None):
    e = {"tool_name": tool, "session_id": "s", "cwd": ROOT, "transcript_path": "C:/t/x.jsonl",
         "tool_input": {"command": cmd}}
    if agent_id:
        e.update(agent_id=agent_id, agent_type="editor")
    return e


def run(hooks_dir, handle, kill_env):
    res = []
    base = os.path.join(hooks_dir, "log", "selftest_s1")
    if os.path.exists(base):
        shutil.rmtree(base, ignore_errors=True)
    os.makedirs(base)
    hits = os.path.join(base, "hits.jsonl")
    argv = ["--hits-path=" + hits]
    calls = []

    def fake(rows):
        def fn(_names):
            calls.append(1)
            return rows
        return fn

    def last():
        r = output.recent_rows(hits)
        return r[-1] if r else {}

    try:
        n0 = len(output.recent_rows(hits))
        out = handle(_ev(agent_id="a1b2"), argv, {}, root=ROOT, procs_fn=fake([]))
        r = last()
        res.append(("e2e: subagent launch logs, prints nothing",
                    out == "" and len(output.recent_rows(hits)) == n0 + 1 and r.get("would_deny")
                    and r.get("reason") == "subagent" and r.get("agent_id") == "a1b2"
                    and r.get("agent_type") == "editor" and r.get("transcript") == "x.jsonl", repr(r)[:300]))
        res.append(("e2e: subagent never reads the process table", not calls, ""))

        out = handle(_ev(), argv, {}, root=ROOT, procs_fn=fake([]))
        r = last()
        res.append(("e2e: main launch, none running", out == "" and not r.get("would_deny")
                    and r.get("counted") and calls, repr(r)[:300]))

        out = handle(_ev(), argv, {}, root=ROOT, procs_fn=fake([(42, "C:\\proj\\game\\server\\Server.exe"),
                                                               (7, "C:/Other/Server.exe"), (9, "")]))
        r = last()
        res.append(("e2e: main launch, one running under root", out == "" and r.get("would_deny")
                    and r.get("reason") == "double" and r.get("running") == [[42, "C:/proj/game/server/Server.exe"]]
                    and r.get("unknown_path_pids") == [9], repr(r)[:300]))

        n1 = len(output.recent_rows(hits))
        out = handle(_ev("tasklist | grep -i server.exe", tool="Bash", agent_id="a"), argv, {}, root=ROOT)
        res.append(("e2e: no launch, no row", out == "" and len(output.recent_rows(hits)) == n1, ""))

        out = handle(_ev(agent_id="a"), argv + ["--deny"], {}, root=ROOT, procs_fn=fake([]))
        try:
            d = json.loads(out)["hookSpecificOutput"]
            ok = d["permissionDecision"] == "deny" and "d-051" in d["permissionDecisionReason"]
        except Exception:
            ok = False
        res.append(("e2e: --deny mode denies (unwired)", ok, out[:200]))
        out = handle(_ev(agent_id="a"), argv + ["--deny"], {kill_env: "log"}, root=ROOT, procs_fn=fake([]))
        res.append(("e2e: kill switch beats --deny", out == "", out[:200]))

        bad_argv = ["--hits-path=" + os.path.join(base, "nul\0bad", "h.jsonl")]
        out = handle(_ev(agent_id="a"), bad_argv, {}, root=ROOT, procs_fn=fake([]))
        res.append(("e2e: unwritable log fails open", out == "", out[:200]))

        broot = base.replace("\\", "/")
        with open(os.path.join(base, "go_srv.sh"), "w", encoding="ascii", newline="\n") as fh:
            fh.write("cd srv\nexec ./HelbreathServer > out.txt 2>&1\n")
        with open(os.path.join(base, "go_cli.sh"), "w", encoding="ascii", newline="\n") as fh:
            fh.write("exec ./Game_x64_linux\n")
        ev = _ev("wsl -e bash %s/go_srv.sh" % broot, agent_id="a")
        ev["cwd"] = broot
        handle(ev, argv, {}, root=broot, procs_fn=fake([]))
        r = last()
        res.append(("e2e: script body read from disk", r.get("kinds") == ["script_body"] and r.get("would_deny"), repr(r)[:300]))
        n2 = len(output.recent_rows(hits))
        ev = _ev("bash ./go_cli.sh", tool="Bash", agent_id="a")
        ev["cwd"] = broot
        handle(ev, argv, {}, root=broot, procs_fn=fake([]))
        res.append(("e2e: client script body, no row", len(output.recent_rows(hits)) == n2, ""))
        ev = _ev("bash C:/outside/go_srv.sh", tool="Bash", agent_id="a")
        handle(ev, argv, {}, root=broot, procs_fn=fake([]))
        res.append(("e2e: script outside root is not read", len(output.recent_rows(hits)) == n2, ""))

        entry = os.path.join(hooks_dir, "server_guard.py")
        for name, stdin in (("garbage stdin", b"not json {"),
                            ("must-fire event", json.dumps(_ev(agent_id="a")).encode("ascii"))):
            p = subprocess.run([sys.executable, "-I", "-S", entry, "--hits-path=" + hits], input=stdin,
                               capture_output=True, timeout=60)
            res.append(("e2e: subprocess %s exits 0, empty stdout" % name,
                        p.returncode == 0 and p.stdout == b"", "rc=%s out=%r err=%r" % (p.returncode, p.stdout[:80], p.stderr[:200])))

        live = procs.by_image(("definitely-not-a-process-name.exe",))
        res.append(("procs: live table read returns a list", isinstance(live, list) and live == [], repr(live)[:100]))
        inside, unknown = procs.under_root([(1, "C:\\proj\\a\\Server.exe"), (2, "C:/projx/Server.exe"), (3, "")], ROOT)
        res.append(("procs: under_root is anchored", inside == [(1, "C:/proj/a/Server.exe")] and unknown == [(3, "")],
                    repr((inside, unknown))))
    finally:
        shutil.rmtree(base, ignore_errors=True)
    res.append(("e2e: cleaned up", not os.path.exists(base), base))
    return res
