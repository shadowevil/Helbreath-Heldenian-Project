"""M1: never launch a game client fullscreen (user, 2026-12-05: "Make sure we don't launch the game in
fullscreen without warning"; editor.md "Never launch a client fullscreen").

The rule: every client gets its own working directory and settings.json; `python
.claude/tools/tester_settings.py <settings.json>` sets windowMode windowed, captureMouse false and audio
off before every launch. A client with no settings.json defaults to borderless fullscreen, and game/client
holds the user's own settings.json, which a test client must not run from.

What is checkable: a Bash / PowerShell / terminal command that puts Game_x64_win(.exe) in program
position (direct, `&`, Start-Process -FilePath, cmd `start`, nohup/env/time/timeout/cmd /c/powershell
-Command/bash -c wrappers, [Diagnostics.Process]::Start). The working directory is resolved from
-WorkingDirectory / start /D / the last cd / the event cwd, with simple `$var = "literal"` and `NAME=literal`
assignments in the same command substituted. It fires when that directory is game/client (the user's),
has no settings.json, has a settings.json whose display.windowMode is not "windowed", or whose file is
unreadable. A call that also runs tester_settings.py is taken as prepared (silent) unless it is game/client.
What is not checkable: a directory built from a variable the call does not define, `$env:`, Join-Path or
any computed path (logged as `cwd_unresolved`, would_deny false); a launch inside a script (a project
script that names the exe and spawns is logged as `script_body`, would_deny false, because its working
directory is not read); a launch by `python -c`, `iex`, an MCP tool (hb_* tools attach to a running
client) or by hand; the settings.json changing after the check (read at the call, not at the launch).

classify() is pure given read_file / read_script (the live hook and the replay both call it). LOG-ONLY:
nothing here blocks. It borrows the quote-aware tokenizer of S1 (read-only).
"""
import json
import os
import re

from rules.execute import s1_one_server_coordinator as s1

RULE_ID = "M1"
MAX_DEPTH = 5
CLIENT_FILES = {"game_x64_win.exe", "game_x64_win"}
PREFILTER = re.compile(r"game_x64_win|(run|start|launch|boot|relaunch)[^\s/\\'\"]*\.(py|ps1|sh)", re.I)
BODY_NAME = re.compile(r"game_x64_win", re.I)
BODY_SPAWN = re.compile(r"Popen|subprocess\.|os\.startfile|os\.system|Start-Process|Process\]::Start|\bnohup\b", re.I)
BODY_PREPARED = re.compile(r"tester_settings|windowMode", re.I)
NET_START = re.compile(r"\[(?:System\.)?Diagnostics\.Process\]::Start\(\s*[\"']([^\"']*game_x64_win(?:\.exe)?)[\"']", re.I)
SP_WD = {"-workingdirectory", "-workingdirector", "-workingdirecto", "-workingdirect", "-workingdirec",
         "-workingdire", "-workingdir", "-workingdi", "-workingd", "-working", "-workin", "-work", "-wor", "-wo"}
SP_SWITCHES = {"-passthru", "-wait", "-nonewwindow", "-usenewenvironment", "-loaduserprofile", "-pass", "-passt"}
USER_DIR = "game/client"
SCRIPT_MAX_BYTES = 256 * 1024
FIRE = {"user_dir", "no_settings", "not_windowed", "unreadable"}

MESSAGE = ("M1 (user, 2026-12-05): never launch a client fullscreen. %s. Give each client its own working "
           "directory and settings.json (never game/client, which holds the user's), run `python "
           ".claude/tools/tester_settings.py <that settings.json>` and launch only on `ok: windowed, mouse "
           "free, muted`, with that directory as the working directory.")
REASON_TEXT = {
    "user_dir": "the working directory is game/client, the user's own (windowMode now %s)",
    "no_settings": "%s has no settings.json, and a client without one starts borderless fullscreen",
    "not_windowed": "%s/settings.json has windowMode %s, not windowed",
    "unreadable": "%s/settings.json cannot be read, so the client falls back to its defaults",
    "cwd_unresolved": "the working directory could not be resolved from the call",
    "script_body": "a script that spawns the client was run; its working directory is not read",
}


# ---- variable expansion -----------------------------------------------------------------------

_PS_ASSIGN = re.compile(r"\$(?:script:|global:)?(\w+)\s*=\s*(?:\"([^\"\n]*)\"|'([^'\n]*)')")
_SH_ASSIGN = re.compile(r"(?:^|[;&|\s])(?:export\s+)?([A-Za-z_]\w*)=(?:\"([^\"\n]*)\"|'([^'\n]*)'|([^\s;&|\"']+))")
_REF = re.compile(r"\$\(\s*\$(\w+)\s*\)|\$\{(\w+)\}|\$(?:script:|global:)?(\w+)(?!\w)(?!\s*=(?!=))")


def _sub(text, vars_):
    def one(m):
        name = m.group(1) or m.group(2) or m.group(3)
        return vars_.get(name.lower(), m.group(0))
    return _REF.sub(one, text)


_CD_ABS = re.compile(r"(?:\bcd|set-location|\bsl|pushd)\s+(?:-literalpath\s+)?[\"']?([A-Za-z]:[\\/][^;\"'\n&|]*)", re.I)


def expand(cmd, ps, cwd=None):
    """cmd with `$name = "literal"` (PowerShell) or `NAME=literal` (POSIX) assignments substituted into
    later uses, to a depth of a few chained assignments. Unknown names are left as they are. In
    PowerShell `$PWD` is the first absolute cd target in the call, else the event cwd."""
    vars_ = {}
    if ps:
        m = _CD_ABS.search(cmd)
        pwd = m.group(1).strip() if m else cwd
        if pwd:
            vars_["pwd"] = pwd.rstrip("\\/")
    rx = _PS_ASSIGN if ps else _SH_ASSIGN
    for m in rx.finditer(cmd):
        val = m.group(2) if m.group(2) is not None else m.group(3)
        if val is None and not ps:
            val = m.group(4)
        if val is None:
            continue
        vars_[m.group(1).lower()] = _sub(val, vars_)
    if not vars_:
        return cmd
    out = cmd
    for _ in range(3):
        nxt = _sub(out, vars_)
        if nxt == out:
            break
        out = nxt
    return out


# ---- finding launches -------------------------------------------------------------------------

def is_client(tok):
    return s1.basename(tok).lower() in CLIENT_FILES


def _launch(ctx, kind, exe, wd=None):
    ctx["launches"].append({"kind": kind, "exe": s1.basename(exe)[:60], "wd": wd, "cd": ctx["cd"]})


def _cd(rest, ctx):
    args = [t[0] for t in rest if not t[0].startswith("-") and t[0].lower() != "/d"]
    if args:
        a = args[0]
        ctx["cd"] = a if (not ctx["cd"] or re.match(r"^([A-Za-z]:|/|\\)", a)) else ctx["cd"].rstrip("/\\") + "/" + a


def _prog(toks, ps, depth, ctx):
    if not toks or depth > MAX_DEPTH:
        return
    head, raw0 = toks[0]
    key = s1._key(head)
    rest = toks[1:]
    if head == "&" or (ps and head == "."):
        if rest:
            rest = [(rest[0][0], rest[0][0])] + rest[1:]
        return _prog(rest, ps, depth, ctx)
    if ps and raw0[:1] in "'\"":
        return
    if is_client(head):
        return _launch(ctx, "direct", head)
    if key in ("cd", "set-location", "sl", "pushd", "chdir"):
        return _cd(rest, ctx)
    if key in ("start-process", "saps") or (key == "start" and ps):
        return _start_process(rest, depth, ctx)
    if key == "start":                               # cmd.exe start ["title"] [/D dir] program
        wd, pos, i = None, [], 0
        while i < len(rest):
            v = rest[i][0]
            if v.lower() == "/d" and i + 1 < len(rest):
                wd = rest[i + 1][0]
                i += 2
                continue
            if not v.startswith("/"):
                pos.append(rest[i])
            i += 1
        for t in pos[:2]:
            if is_client(t[0]):
                return _launch(ctx, "cmd_start", t[0], wd)
        return
    if key == "cmd":
        for i, t in enumerate(rest):
            if t[0].lower() in ("/c", "/k"):
                _analyze(s1._join(rest[i + 1:]), False, depth + 1, ctx)
                return
        return
    if key in s1.PWSH:
        i = 0
        while i < len(rest):
            o = rest[i][0].lower()
            if o in ("-command", "-c", "-co", "-com", "-comm"):
                return _analyze(s1._join(rest[i + 1:]), True, depth + 1, ctx)
            if o in ("-file", "-f", "-fi", "-fil"):
                if i + 1 < len(rest):
                    _script(rest[i + 1][0], ctx)
                return
            if o in s1.PS_VALUE_OPTS:
                i += 2
                continue
            if o.startswith("-"):
                i += 1
                continue
            return _script(rest[i][0], ctx) if re.search(r"\.ps1$", rest[i][0], re.I) \
                else _analyze(s1._join(rest[i:]), True, depth + 1, ctx)
        return
    if key in s1.SHELLS:
        i = 0
        while i < len(rest):
            o = rest[i][0]
            if o == "--":
                i += 1
                break
            if o in ("-o", "+o", "--rcfile", "--init-file"):
                i += 2
                continue
            if o.startswith("-") and not o.startswith("--") and "c" in o[1:]:
                if i + 1 < len(rest):
                    _analyze(rest[i + 1][0], False, depth + 1, ctx)
                return
            if o.startswith("-") or o.startswith("+"):
                i += 1
                continue
            break
        if i < len(rest):
            _prog([rest[i]] + rest[i + 1:], False, depth + 1, ctx)
        return
    if key == "timeout":
        i = 0
        while i < len(rest) and rest[i][0].startswith("-"):
            i += 2 if rest[i][0] in ("-s", "-k", "--signal", "--kill-after") else 1
        if not ps:
            return _prog(rest[i + 1:], ps, depth + 1, ctx)
        return
    if key in s1.SIMPLE_WRAPPERS:
        i = 0
        while i < len(rest) and (rest[i][0].startswith("-") or re.match(r"^[A-Za-z_]\w*=", rest[i][0])):
            i += 1
        return _prog(rest[i:], ps, depth + 1, ctx)
    if key in s1.PYS:
        for t in rest:
            if not t[0].startswith("-"):
                if re.search(r"\.py$", t[0], re.I):
                    _script(t[0], ctx)
                return
        return
    if re.search(r"\.(ps1|sh|bat|cmd)$", head, re.I):
        return _script(head, ctx)


def _script(path, ctx):
    ctx["scripts"].append({"path": path, "cd": ctx["cd"]})


def _start_process(rest, depth, ctx):
    target, args, wd, i = None, "", None, 0
    while i < len(rest):
        v = rest[i][0]
        o = v.lower()
        if o.startswith("-") and len(o) > 1:
            name, _, inline = o.partition(":")
            if name in ("-filepath", "-file", "-path", "-literalpath", "-fi", "-fil", "-filep"):
                target = v.split(":", 1)[1] if inline else (rest[i + 1][0] if i + 1 < len(rest) else None)
                i += 1 if inline else 2
                continue
            if name in SP_WD:
                wd = v.split(":", 1)[1] if inline else (rest[i + 1][0] if i + 1 < len(rest) else None)
                i += 1 if inline else 2
                continue
            if name in ("-argumentlist", "-args", "-a", "-arg", "-argumentl"):
                args = v.split(":", 1)[1] if inline else (rest[i + 1][0] if i + 1 < len(rest) else "")
                i += 1 if inline else 2
                continue
            i += 1 if (name in SP_SWITCHES or inline) else 2
            continue
        if target is None:
            target = v
        elif not args:
            args = v
        i += 1
    if not target:
        return
    if is_client(target):
        return _launch(ctx, "start_process", target, wd)
    if s1._key(target) in s1.PWSH | s1.SHELLS | {"cmd"} and BODY_NAME.search(args):
        sub = {"cd": wd or ctx["cd"], "launches": [], "scripts": []}
        tk = s1._key(target)
        m = re.search(r"(?:^|\s)(?:-c\w*|/c|/k)\s+(.*)$", args, re.I | re.S)
        if m:
            _analyze(m.group(1), tk in s1.PWSH, depth + 1, sub)
        else:
            _analyze(target + " " + args.replace(",", " "), True, depth + 1, sub)
        ctx["launches"].extend(sub["launches"])


def _analyze(cmd, ps, depth, ctx):
    if depth > MAX_DEPTH or not cmd:
        return
    for m in NET_START.finditer(cmd):
        _launch(ctx, "net_start", m.group(1))
    for seg in s1.tokenize(cmd, ps):
        _prog(s1._strip_assign(seg, ps), ps, depth, ctx)


# ---- judging ----------------------------------------------------------------------------------

def _norm(p):
    return (p or "").replace("\\", "/").rstrip("/")


def _mode(read_file, settings_path):
    """(status, mode): status 'ok', 'missing', 'unreadable'; mode the display.windowMode text."""
    text = read_file(settings_path)
    if text is None:
        return "missing", ""
    try:
        data = json.loads(text.lstrip("\ufeff"))
        mode = ((data.get("display") or {}).get("windowMode"))
    except Exception:
        return "unreadable", ""
    return "ok", mode if isinstance(mode, str) else ""


def _judge_launch(l, cwd, root, read_file, prepared):
    """Status for one launch: user_dir | no_settings | not_windowed | unreadable | prepared | ok |
    cwd_unresolved; plus the resolved dir and the mode."""
    d = s1.resolve(l["wd"] or ".", cwd, l["cd"])
    out = {"dir": d, "mode": "", "status": "cwd_unresolved"}
    if not d:
        return out
    r = _norm(root).lower()
    if r and _norm(d).lower() == (r + "/" + USER_DIR).lower():
        st, mode = _mode(read_file, d + "/settings.json")
        out.update(status="user_dir", mode=mode or st)
        return out
    st, mode = _mode(read_file, d + "/settings.json")
    if prepared:
        out.update(status="prepared", mode=mode or st)
    elif st == "missing":
        out.update(status="no_settings")
    elif st == "unreadable":
        out.update(status="unreadable")
    elif mode != "windowed":
        out.update(status="not_windowed", mode=mode or "(unset)")
    else:
        out.update(status="ok", mode=mode)
    return out


def classify(cmd, ps, cwd=None, root=None, read_file=None, read_script=None):
    """{launches:[{kind, exe, dir, mode, status}]} for a command that launches a client, else None."""
    if not isinstance(cmd, str) or not PREFILTER.search(cmd):
        return None
    read_file = read_file or (lambda p: None)
    text = expand(cmd, ps, cwd)
    ctx = {"cd": None, "launches": [], "scripts": []}
    _analyze(text, ps, 0, ctx)
    prepared = "tester_settings" in text.lower()
    out = []
    for l in ctx["launches"][:6]:
        j = _judge_launch(l, cwd, root, read_file, prepared)
        out.append({"kind": l["kind"], "exe": l["exe"], "dir": j["dir"][-120:], "mode": j["mode"], "status": j["status"]})
    if not out and read_script:
        for s in ctx["scripts"][:3]:
            ap = s1.resolve(s["path"], cwd, s["cd"])
            body = read_script(ap) if ap else None
            if body and BODY_NAME.search(body) and BODY_SPAWN.search(body):
                st = "prepared" if BODY_PREPARED.search(body) else "script_body"
                out.append({"kind": "script_body", "exe": s1.basename(ap), "dir": "", "mode": "", "status": st})
                break
    return {"launches": out} if out else None


def judge(cls, subagent):
    """The row fields for a classified call, or None when every launch is fine."""
    if not cls:
        return None
    bad = [l for l in cls["launches"] if l["status"] in FIRE | {"cwd_unresolved", "script_body"}]
    if not bad:
        return None
    bad.sort(key=lambda l: (l["status"] not in FIRE, l["status"]))
    w = bad[0]
    would = w["status"] in FIRE
    detail = {"user_dir": w["mode"], "no_settings": w["dir"], "not_windowed": None, "unreadable": w["dir"]}
    txt = REASON_TEXT[w["status"]]
    if w["status"] == "not_windowed":
        txt = txt % (w["dir"], w["mode"])
    elif w["status"] in detail:
        txt = txt % detail[w["status"]]
    return {"rule": RULE_ID, "status": w["status"], "kinds": sorted({l["kind"] for l in cls["launches"]}),
            "statuses": sorted({l["status"] for l in cls["launches"]}), "dir": w["dir"], "mode": w["mode"],
            "n_launch": len(cls["launches"]), "subagent": bool(subagent), "would_deny": would,
            "message": MESSAGE % txt}


def message(row):
    return row.get("message") or ""


# ---- self-test --------------------------------------------------------------------------------

ROOT = "C:/proj"
FS = {
    "C:/proj/game/client/settings.json": json.dumps({"display": {"windowMode": "windowed"}}),
    "C:/proj/.claude/scratch/t/a/settings.json": json.dumps({"display": {"windowMode": "windowed"}}),
    "C:/proj/.claude/scratch/t/b/settings.json": json.dumps({"display": {"windowMode": "exclusive_fullscreen"}}),
    "C:/proj/.claude/scratch/t/c/settings.json": json.dumps({"display": {"windowMode": "borderless_fullscreen"}}),
    "C:/proj/.claude/scratch/t/d/settings.json": json.dumps({"display": {}}),
    "C:/proj/.claude/scratch/t/e/settings.json": "{not json",
    "C:/proj/.claude/scratch/t/bom/settings.json": "\ufeff" + json.dumps({"display": {"windowMode": "windowed"}}),
}
SCRIPTS = {
    "C:/proj/.claude/scratch/t/launch_it.py": "import subprocess\nsubprocess.Popen([r'C:/x/Game_x64_win.exe'])\n",
    "C:/proj/.claude/scratch/t/launch_ok.py": "import subprocess\nsubprocess.run(['python','tester_settings.py','s.json'])\nsubprocess.Popen(['Game_x64_win.exe'])\n",
    "C:/proj/.claude/scratch/t/launch_read.py": "print('Game_x64_win.exe is the client')\n",
}
T = "C:/proj/.claude/scratch/t"
TW = r"C:\proj\.claude\scratch\t"

# (name, ps, command, expected status of the worst launch or None for silent/no launch)
SELF_TEST = [
    # must fire
    ("ps Start-Process in game/client", True,
     r'Start-Process -FilePath "C:\proj\game\client\Game_x64_win.exe" -WorkingDirectory "C:\proj\game\client" -PassThru', "user_dir"),
    ("ps scratch exe, working dir game/client", True,
     r'$p = Start-Process -FilePath "%s\a\Game_x64_win.exe" -ArgumentList "--agent-bridge-port=8891" -WorkingDirectory "C:\proj\game\client" -PassThru' % TW,
     "user_dir"),
    ("ps exclusive settings", True, r'Start-Process -FilePath "%s\b\Game_x64_win.exe" -WorkingDirectory "%s\b"' % (TW, TW), "not_windowed"),
    ("ps borderless settings", True, r'Start-Process "%s\c\Game_x64_win.exe" -WorkingDirectory "%s\c"' % (TW, TW), "not_windowed"),
    ("ps windowMode unset", True, r'Start-Process -FilePath "%s\d\Game_x64_win.exe" -WorkingDirectory "%s\d"' % (TW, TW), "not_windowed"),
    ("ps no settings.json", True, r'Start-Process -FilePath "%s\none\Game_x64_win.exe" -WorkingDirectory "%s\none"' % (TW, TW), "no_settings"),
    ("ps broken settings.json", True, r'Start-Process -FilePath "%s\e\Game_x64_win.exe" -WorkingDirectory "%s\e"' % (TW, TW), "unreadable"),
    ("ps no working directory, cwd is the project", True, r'Start-Process -FilePath "%s\a\Game_x64_win.exe"' % TW, "no_settings"),
    ("ps variables expanded", True,
     r'$base="%s\b"; $a = Start-Process -FilePath "$base\Game_x64_win.exe" -ArgumentList "--agent-bridge-port=8891" -WorkingDirectory "$base" -PassThru' % TW,
     "not_windowed"),
    ("ps chained variables", True,
     r"""$r='C:\proj'; $d="$r\game\client"; Start-Process -FilePath "$d\Game_x64_win.exe" -WorkingDirectory $d""", "user_dir"),
    ("ps two clients, second bad", True,
     r'$x = Start-Process -FilePath "%s\a\Game_x64_win.exe" -WorkingDirectory "%s\a"; $y = Start-Process -FilePath "%s\b\Game_x64_win.exe" -WorkingDirectory "%s\b"' % (TW, TW, TW, TW),
     "not_windowed"),
    ("ps call operator after Set-Location", True, r"Set-Location C:\proj\game\client; & .\Game_x64_win.exe --agent-bridge-port=8891", "user_dir"),
    ("ps call operator, cwd is the project root", True, r'& "C:\proj\bin\client\Debug\Game_x64_win.exe"', "no_settings"),
    ("bash cd game/client then nohup", False,
     "cd /c/proj/game/client && (nohup ../../bin/client/Debug/Game_x64_win.exe --agent-bridge-port=8902 >/dev/null 2>&1 & echo started)", "user_dir"),
    ("bash cd scratch exclusive", False, "cd %s/b && ./Game_x64_win.exe --agent-bridge-port=8895" % "/c/proj/.claude/scratch/t", "not_windowed"),
    ("bash env wrapper no settings", False, "cd /c/proj/.claude/scratch/t/none && env FOO=1 ./Game_x64_win.exe", "no_settings"),
    ("bash variable dir", False, "D=/c/proj/.claude/scratch/t/c; cd $D && ./Game_x64_win.exe", "not_windowed"),
    ("cmd start /D no settings", False, r'cmd /c start "" /D "%s\none" "%s\none\Game_x64_win.exe"' % (TW, TW), "no_settings"),
    ("cmd /c start in game/client", False, r'cmd /c "cd /d C:\proj\game\client && start Game_x64_win.exe"', "user_dir"),
    ("powershell -Command wraps Start-Process", False,
     r"""powershell -NoProfile -Command "Start-Process -FilePath '%s\b\Game_x64_win.exe' -WorkingDirectory '%s\b'" """.strip() % (TW, TW),
     "not_windowed"),
    ("Start-Process powershell ArgumentList", True,
     r"""Start-Process powershell -ArgumentList "-Command & '%s\b\Game_x64_win.exe'" -WorkingDirectory "%s\b" """.strip() % (TW, TW),
     "not_windowed"),
    (".NET Process.Start", True, r'[System.Diagnostics.Process]::Start("C:\proj\bin\client\Debug\Game_x64_win.exe")', "no_settings"),
    ("slash path ps in game/client", True, 'Start-Process -FilePath "C:/proj/game/client/Game_x64_win.exe" -WorkingDirectory "C:/proj/game/client"', "user_dir"),
    ("relative working dir", True, r'Start-Process -FilePath ".\bin\Game_x64_win.exe" -WorkingDirectory ".\game\client"', "user_dir"),
    ("ps $PWD is the event cwd", True,
     r'$p = Start-Process -FilePath "$PWD\game\client\Game_x64_win.exe" -WorkingDirectory "$PWD\game\client" -PassThru', "user_dir"),
    ("ps $PWD after an absolute cd", True,
     r'cd C:\proj\.claude\scratch\t; $d="$PWD\b"; Start-Process -FilePath "$d\Game_x64_win.exe" -WorkingDirectory $d', "not_windowed"),
    ("launcher script that spawns the client", False, "python %s/launch_it.py 8891" % "/c/proj/.claude/scratch/t", "script_body"),
    ("unresolved env directory", True, r'Start-Process -FilePath "$env:CLIENT\Game_x64_win.exe" -WorkingDirectory "$env:CLIENT"', "cwd_unresolved"),
    ("user_dir wins over a prepared copy", True,
     r'python .claude/tools/tester_settings.py x\settings.json; Start-Process -FilePath "C:\proj\game\client\Game_x64_win.exe" -WorkingDirectory "C:\proj\game\client"', "user_dir"),
    # must not fire
    ("ps windowed scratch dir", True, r'Start-Process -FilePath "%s\a\Game_x64_win.exe" -WorkingDirectory "%s\a" -PassThru' % (TW, TW), None),
    ("ps windowed with BOM", True, r'Start-Process -FilePath "%s\bom\Game_x64_win.exe" -WorkingDirectory "%s\bom"' % (TW, TW), None),
    ("ps variables, windowed", True, r'$d="%s\a"; Start-Process -FilePath "$d\Game_x64_win.exe" -ArgumentList "--agent-bridge-port=8893" -WorkingDirectory $d -PassThru' % TW, None),
    ("bash cd windowed", False, "cd /c/proj/.claude/scratch/t/a && nohup ./Game_x64_win.exe --agent-bridge-port=8891 &", None),
    ("prepared in the same call", True,
     r'python C:\proj\.claude\tools\tester_settings.py "%s\none\settings.json"; Start-Process -FilePath "%s\none\Game_x64_win.exe" -WorkingDirectory "%s\none"' % (TW, TW, TW), None),
    ("ps Set-Location to windowed dir", True, r"Set-Location %s\a; & .\Game_x64_win.exe" % TW, None),
    ("launcher script that prepares first", False, "python %s/launch_ok.py" % "/c/proj/.claude/scratch/t", None),
    ("script that only mentions the name", False, "python %s/launch_read.py" % "/c/proj/.claude/scratch/t", None),
    ("Get-Process by name", True, "Get-Process Game_x64_win -ErrorAction SilentlyContinue | Select-Object Id,Path", None),
    ("Stop-Process by name", True, "Stop-Process -Name Game_x64_win -Force", None),
    ("Get-CimInstance filter", True, "Get-CimInstance Win32_Process -Filter \"Name='Game_x64_win.exe'\" | Select-Object ProcessId", None),
    ("tasklist", False, 'tasklist //FI "IMAGENAME eq Game_x64_win.exe" //FO CSV', None),
    ("taskkill", False, "taskkill //PID 17544 //F", None),
    ("copy the exe", True, r'Copy-Item C:\proj\build\t\Game_x64_win.exe "C:\proj\game\client\Game_x64_win.exe"', None),
    ("hash the exe", True, r'(Get-FileHash "C:\proj\game\client\Game_x64_win.exe").Hash', None),
    ("ls the exe", False, "ls -la /c/proj/bin/client/Debug/Game_x64_win.exe", None),
    ("rm the exe", False, 'rm "/c/proj/.claude/scratch/editor/x/Game_x64_win.exe"', None),
    ("grep for the name", False, "grep -rn Game_x64_win sources/client/Client.vcxproj", None),
    ("git rm cached lib", False, "git rm --cached -f --quiet -- sources/ReleaseDbg/Game_x64_win.lib", None),
    ("Test-Path the exe", True, r'Test-Path "C:\proj\game\client\Game_x64_win.exe"', None),
    ("commit message prose", False, 'git commit -m "run Game_x64_win.exe windowed"', None),
    ("start the server instead", True, r'Start-Process -FilePath "C:\proj\game\server\Server.exe" -WorkingDirectory "C:\proj\game\server"', None),
    ("echo", False, "echo Game_x64_win.exe", None),
    ("empty", False, "", None),
]


def _rf(p):
    return FS.get(_norm(p))


def _rs(p):
    return SCRIPTS.get(_norm(p))


def run_self_test():
    out = []
    for name, ps, cmd, want in SELF_TEST:
        c = classify(cmd, ps, cwd=ROOT, root=ROOT, read_file=_rf, read_script=_rs)
        row = judge(c, False)
        got = row["status"] if row else None
        ok = got == want
        out.append(("classify: " + name, ok, "" if ok else "got %r want %r (%r)" % (got, want, c)))
    two = classify(r'Start-Process -FilePath "%s\b\Game_x64_win.exe" -WorkingDirectory "%s\b"; Start-Process -FilePath "%s\c\Game_x64_win.exe" -WorkingDirectory "%s\c"' % (TW, TW, TW, TW),
                   True, cwd=ROOT, root=ROOT, read_file=_rf)
    out.append(("classify: counts two launches", bool(two) and len(two["launches"]) == 2, repr(two)[:150]))
    row = judge(classify(r'Start-Process -FilePath "%s\b\Game_x64_win.exe" -WorkingDirectory "%s\b"' % (TW, TW), True,
                         cwd=ROOT, root=ROOT, read_file=_rf), True)
    out.append(("judge: row, message and subagent flag", bool(row) and row["would_deny"] and row["subagent"]
                and "tester_settings.py" in row["message"] and "exclusive_fullscreen" in row["message"], repr(row)[:260]))
    row = judge(classify(r'Start-Process -FilePath "$env:X\Game_x64_win.exe" -WorkingDirectory "$env:X"', True, cwd=ROOT, root=ROOT, read_file=_rf), False)
    out.append(("judge: unresolved is logged, never would_deny", bool(row) and not row["would_deny"], repr(row)[:200]))
    one = classify(r'$exe = "C:\proj\game\client\Game_x64_win.exe"; $wd = "C:\proj\game\client"; $b = Start-Process -FilePath $exe -WorkingDirectory $wd -PassThru',
                   True, cwd=ROOT, root=ROOT, read_file=_rf)
    out.append(("classify: assignment targets are not launches", bool(one) and len(one["launches"]) == 1
                and one["launches"][0]["status"] == "user_dir", repr(one)[:200]))
    out.append(("classify: non-string", classify(None, False) is None, ""))
    out.append(("expand: chained assignments", expand('$a="C:\\x"; $b="$a\\y"; echo $b', True).endswith(r"echo C:\x\y"), ""))
    out.append(("classify: no read_file means missing", judge(classify(r'Start-Process "C:\q\Game_x64_win.exe" -WorkingDirectory "C:\q"', True, cwd=ROOT, root=ROOT), False)["status"] == "no_settings", ""))
    return out
