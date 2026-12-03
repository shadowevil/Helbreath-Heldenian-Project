"""S1: only the coordinator runs a game server, one at a time (user, 2026-11-27, d-051: "Also you
need to stop running multiple servers or letting agents run their own server. You control and
manage servers. Agents run the clients").

What is checkable: a Bash / PowerShell / terminal command whose text starts a server binary
(Server.exe, HelbreathServer) in program position: directly, through Start-Process / start / & / cmd
/c / powershell -Command / bash -c / wsl / timeout / nohup / gdb --args, or as a path argument to a
script or an inline spawn. The hook input's agent_id says whether a subagent made the call; for the
main session the entry point counts server processes already running under the project.
What is not checkable: launches done inside a script that names no server binary on its command
line, a server started by an MCP tool or by hand, and WSL-side processes (never counted: shelling out
to wsl is slow and can boot the VM).

classify() and judge() are pure (the live hook and the replay both call them); the process list is
passed in. LOG-ONLY: nothing here blocks.
"""
import os
import re

RULE_ID = "S1"
SERVER_KEYS = {"server", "helbreathserver"}        # basename, lower-case, ".exe" dropped
SERVER_FILES = {"server.exe", "helbreathserver", "helbreathserver.exe"}
HIGH, MEDIUM, LOW = "high", "medium", "low"
MAX_DEPTH = 5

SPAWN_RE = re.compile(r"\b(Popen|subprocess\.(run|call|check_call|check_output)|os\.(system|startfile|"
                      r"spawn\w*|exec\w*|popen)|Start-Process|child_process|execFile|spawnSync)\b")
SERVER_TEXT_RE = re.compile(r"(server\.exe|helbreathserver)", re.I)
NET_START_RE = re.compile(r"\[(System\.)?Diagnostics\.Process\]::Start\(\s*[\"']?[^\"')]*?"
                          r"(server\.exe|helbreathserver)", re.I)
PS_JOIN_RE = re.compile(r"Start-Process\s+(-FilePath\s+)?\(\s*Join-Path\s[^)]*?(server\.exe|helbreathserver)", re.I)
SCRIPT_HEAD_RE = re.compile(r"\.(sh|bash|py|ps1|cmd|bat)$", re.I)
SCRIPT_EXT_RE = re.compile(r"\.(sh|bash|py|ps1|cmd|bat)([\"'\s;|&)]|$)", re.I)
EXEMPT_SCRIPTS = {"check_server_template.py"}      # product tool: runs Server.exe --write-config-template
TICKET_CLI_RE = re.compile(r"(^|/)(tickets/(tickets|author)\.py|tickets\.py)$", re.I)   # HH-0197 N1: prose args only
EXEMPT_ARGS = {"--write-config-template"}           # a template dump, not a running server
KEYWORDS = {"if", "then", "do", "else", "elif", "while", "until", "!"}
NON_START_VERBS ={"stop", "status", "kill", "wait", "tail", "logs", "log", "pid", "--stop", "--status"}
NOT_LAUNCHER_PREFIX =("build", "deploy", "make_", "check_", "gen_", "extract_")
LAUNCHER_RE = re.compile(r"(^|[_-])(run|start|launch|boot)([_.-]|$)", re.I)
LAUNCHER_HINT = re.compile(r"linux|server|srv", re.I)
PREFILTER_SCRIPT_RE = re.compile(r"(run|start|launch|boot)[^\s/\\'\"]*\.(sh|py|ps1)", re.I)
STOP_PROGS = {"stop-process", "spps", "kill", "taskkill", "pkill", "killall"}
COPY_PROGS = {"cp", "copy", "copy-item", "cpi", "chmod", "install", "move-item", "mv"}
SIMPLE_WRAPPERS = {"nohup", "setsid", "exec", "time", "sudo", "nice", "ionice", "stdbuf", "env",
                   "command", "builtin", "xvfb-run", "catchsegv", "unbuffer", "valgrind", "strace",
                   "ltrace", "chrt", "taskset"}
SHELLS = {"bash", "sh", "zsh", "dash", "ksh"}
PWSH = {"powershell", "pwsh"}
PYS = {"python", "python3", "py", "pythonw", "node"}
PS_VALUE_OPTS = {"-executionpolicy", "-ex", "-ep", "-windowstyle", "-w", "-configurationname",
                 "-outputformat", "-of", "-inputformat", "-if", "-workingdirectory", "-wd", "-version",
                 "-v", "-settingsfile", "-psconsolefile"}
WSL_VALUE_OPTS = {"-d", "--distribution", "-u", "--user", "--cd", "--shell-type", "--distribution-id"}
WSL_ADMIN = {"-l", "--list", "--shutdown", "-t", "--terminate", "--install", "--status", "--update",
             "--export", "--import", "--unregister", "--mount", "--unmount", "--help", "--version",
             "--set-default", "-s", "--set-version", "--set-default-version", "--manage"}
SP_SWITCHES = {"-passthru", "-wait", "-nonewwindow", "-usenewenvironment", "-loaduserprofile"}
GDB_VALUE_OPTS = {"-ex", "-x", "-iex", "-ix", "-cd", "-d", "-s", "-e", "-se", "-eval-command",
                  "-command", "-directory"}
GDB_ATTACH = {"-p", "-pid", "--pid", "-c", "-core", "--core"}

MSG_SUB = ("S1 (d-051): only the main session starts or restarts a game server; agents run clients. "
           "This call starts %s. Ask the coordinator to start it, or use the server it already runs.")
MSG_MAIN = ("S1 (d-051): a game server is already running under this project (%s). Run one at a "
            "time: stop it by PID first, or reuse it.")


# ---- tokenizer -------------------------------------------------------------------------------

def tokenize(cmd, ps):
    """Split a command line into segments of tokens (value, raw). Unquoted ; | || && newline,
    a background &, ( ) and standalone { } end a segment. A redirect target is dropped, # starts a
    comment. ps selects PowerShell quoting (backtick escapes, '' and "" doubling) over POSIX."""
    segs = [[]]
    st = {"val": [], "raw": [], "have": False, "skip": False}

    def flush():
        if st["have"]:
            if st["skip"]:
                st["skip"] = False
            else:
                segs[-1].append(("".join(st["val"]), "".join(st["raw"])))
        st["val"], st["raw"], st["have"] = [], [], False

    def newseg():
        flush()
        st["skip"] = False
        if segs[-1]:
            segs.append([])

    i, n = 0, len(cmd)
    heredocs = []                                # POSIX here-doc delimiters waiting for the newline
    while i < n:
        c = cmd[i]
        nxt = cmd[i + 1:i + 3]
        if c == ("`" if ps else "\\") and (nxt[:1] == "\n" or nxt == "\r\n"):
            flush()                              # line continuation: the command goes on
            i += 2 if nxt[:1] == "\n" else 3
            continue
        if c in " \t\r":
            flush()
            i += 1
            continue
        if c == "\n" and ps:
            j = i - 1
            while j >= 0 and cmd[j] in " \t\r":
                j -= 1
            if j >= 0 and cmd[j] == ",":         # PowerShell: a trailing comma continues the line
                flush()
                i += 1
                continue
        if c == "\n" and heredocs:
            newseg()
            i += 1
            while heredocs and i < n:            # skip each here-doc body up to its delimiter line
                delim, strip_tabs = heredocs.pop(0)
                while i < n:
                    e = cmd.find("\n", i)
                    line = cmd[i:e if e >= 0 else n].rstrip("\r")
                    i = n if e < 0 else e + 1
                    if (line.lstrip("\t") if strip_tabs else line) == delim:
                        break
            continue
        if c in "\n;":
            newseg()
            i += 1
            continue
        if not ps and cmd[i:i + 2] == "<<" and cmd[i:i + 3] != "<<<":
            flush()
            j = i + 2
            strip_tabs = j < n and cmd[j] == "-"
            j += 1 if strip_tabs else 0
            while j < n and cmd[j] in " \t":
                j += 1
            k = j
            while k < n and cmd[k] not in " \t\r\n;|&<>()":
                k += 1
            delim = cmd[j:k].strip("'\"")
            if delim:
                heredocs.append((delim, strip_tabs))
            i = k
            continue
        if ps and c == "@" and nxt[:1] in "'\"" and cmd[i + 2:i + 3] in ("\n", "\r"):
            q = nxt[:1]
            e = cmd.find("\n" + q + "@", i + 2)
            body = cmd[i + 2:e if e >= 0 else n]
            st["val"].append(body)               # a here-string is one string value
            st["raw"].append(q + body + q)
            st["have"] = True
            i = n if e < 0 else e + 3
            continue
        if c == "|":
            newseg()
            i += 2 if cmd[i:i + 2] == "||" else 1
            continue
        if c == "&":
            if cmd[i:i + 2] == "&&":
                newseg()
                i += 2
                continue
            if cmd[i:i + 2] == "&>":
                flush()
                st["skip"] = True
                i += 3 if cmd[i:i + 3] == "&>>" else 2
                continue
            if not st["have"] and not segs[-1]:
                segs[-1].append(("&", "&"))   # PowerShell call operator at statement start
                i += 1
                continue
            newseg()                          # POSIX background: the next command starts here
            i += 1
            continue
        if c in "<>":
            if st["have"] and "".join(st["val"]).isdigit() and not st["raw"][0] in "'\"":
                st["val"], st["raw"], st["have"] = [], [], False   # fd number before >
            flush()
            j = i + 1
            if j < n and cmd[j] == c:
                j += 1
            if j < n and cmd[j] == "&":
                j += 1
                while j < n and (cmd[j].isdigit() or cmd[j] == "-"):
                    j += 1
            else:
                st["skip"] = True
            i = j
            continue
        if c in "()":
            if c == "(" and st["have"] and "".join(st["val"]).endswith("$"):
                st["val"].pop()
                st["raw"].pop()
            newseg()
            i += 1
            continue
        if c in "{}" and not st["have"] and (i + 1 >= n or cmd[i + 1] in " \t\r\n;"):
            newseg()
            i += 1
            continue
        if c == "#" and not st["have"]:
            while i < n and cmd[i] != "\n":
                i += 1
            continue
        if c == "$" and i + 1 < n and cmd[i + 1] == "{":
            j = cmd.find("}", i)
            j = n if j < 0 else j + 1
            st["val"].append(cmd[i:j])
            st["raw"].append(cmd[i:j])
            st["have"] = True
            i = j
            continue
        if c in "'\"":
            q = c
            st["raw"].append(c)
            st["have"] = True
            i += 1
            while i < n:
                d = cmd[i]
                if d == q:
                    if ps and i + 1 < n and cmd[i + 1] == q:
                        st["val"].append(q)
                        i += 2
                        continue
                    break
                if q == '"' and ps and d == "`" and i + 1 < n:
                    st["val"].append(cmd[i + 1])
                    i += 2
                    continue
                if q == '"' and not ps and d == "\\" and i + 1 < n and cmd[i + 1] in '"\\$`':
                    st["val"].append(cmd[i + 1])
                    i += 2
                    continue
                st["val"].append(d)
                i += 1
            st["raw"].append(q)
            i += 1
            continue
        if ps and c == "`" and i + 1 < n:
            st["val"].append(cmd[i + 1])
            st["raw"].append(cmd[i:i + 2])
            st["have"] = True
            i += 2
            continue
        st["val"].append(c)
        st["raw"].append(c)
        st["have"] = True
        i += 1
    flush()
    return [s for s in segs if s]


# ---- segment analysis ------------------------------------------------------------------------

def basename(tok):
    t = re.sub(r"%~[A-Za-z]*[0-9]|%[A-Za-z_][A-Za-z0-9_]*%", "/", tok)   # batch %~dp0, %CD% act as a dir
    t = t.replace("\\", "/").rstrip("/")
    return t.rsplit("/", 1)[-1]


def _key(tok):
    b = basename(tok).lower()
    return b[:-4] if b.endswith(".exe") else b


def is_server(tok):
    return basename(tok).lower() in SERVER_FILES


def _is_path(tok):
    return "/" in tok or "\\" in tok


def _strip_assign(toks, ps):
    """Drop leading assignments and casts. Returns the rest, or [] when the RHS is only a value."""
    while toks:
        v, raw = toks[0]
        if raw in KEYWORDS and len(toks) > 1:
            toks = toks[1:]
            continue
        if raw.startswith("[") and raw.endswith("]") and len(toks) > 1:
            toks = toks[1:]
            continue
        if ps and raw.startswith("$") and len(toks) > 1 and toks[1][1] in ("=", "+="):
            toks = toks[2:]
            if toks and toks[0][1][:1] in "'\"":
                return []
            continue
        m = re.match(r"^\$[\w:.]+=(.*)$", raw, re.S) if ps else None
        if m:
            rhs = m.group(1)
            if not rhs or rhs[:1] in "'\"":
                return []
            toks = [(v[v.index("=") + 1:], rhs)] + toks[1:]
            continue
        if not ps and re.match(r"^[A-Za-z_]\w*=", raw):
            toks = toks[1:]
            continue
        break
    return toks


def _join(toks):
    return " ".join(t[0] for t in toks)


def analyze(cmd, ps, depth=0, ctx=None):
    """Findings [{kind, binary, confidence}] for one command string; ctx collects side facts."""
    ctx = ctx if ctx is not None else new_ctx()
    out = []
    if depth > MAX_DEPTH or not cmd:
        return out
    m = NET_START_RE.search(cmd)
    if m:
        _hit(out, ctx, {"kind": "net_process_start", "binary": m.group(2), "confidence": HIGH})
    m = PS_JOIN_RE.search(cmd)
    if m:
        _hit(out, ctx, {"kind": "start_process", "binary": m.group(2), "confidence": HIGH})
    for seg in tokenize(cmd, ps):
        _prog(_strip_assign(seg, ps), ps, depth, out, ctx)
    return out


def new_ctx():
    """stops: before any launch in this call, a stop named a server (or a target the hook cannot
    read, such as $p.Id): a restart. stop_pids: literal PIDs stopped before any launch; the entry
    point drops them from the running list, so stopping a client's PID resets nothing."""
    return {"stops": False, "stop_pids": set(), "copies": False, "scripts": [], "low": [], "cd": None,
            "n_launch": 0}


SERVER_PROC_RE = re.compile(r"^(helbreath)?server(\.exe)?$", re.I)


def _stop_target(key, rest, ctx):
    """Record what a stop or kill before any launch aims at: a server name, literal PIDs, or unknown."""
    vals = [t[0] for t in rest]
    names, pids, unknown = [], [], False
    i = 0
    while i < len(vals):
        v = vals[i]
        o = v.lower()
        nxt = vals[i + 1] if i + 1 < len(vals) else ""
        if key in ("stop-process", "spps"):
            if o in ("-id",):
                pids += nxt.split(",")
                i += 2
                continue
            if o in ("-name", "-processname"):
                names += nxt.split(",")
                i += 2
                continue
            if o.startswith("-"):
                i += 1
                continue
            pids += v.split(",")                 # positional -Id
        elif key == "taskkill":
            t = o.lstrip("/")
            if v.startswith("/") and t == "im":
                names.append(nxt)
                i += 2
                continue
            if v.startswith("/") and t == "pid":
                pids.append(nxt)
                i += 2
                continue
        elif key == "kill":
            if not o.startswith("-"):
                pids.append(v)
        elif not o.startswith("-"):              # pkill / killall: a name or pattern
            names.append(v)
        i += 1
    if not names and not pids:
        unknown = True                           # $p | Stop-Process, or no readable target
    for p in pids:
        p = p.strip()
        if p.isdigit():
            ctx["stop_pids"].add(int(p))
        elif p:
            unknown = True                       # $p.Id, %1: cannot tell whose process it is
    if unknown or any(_names_server(n, key) for n in names):
        ctx["stops"] = True


def _names_server(name, key):
    """A stop target names a server: Server, Server.exe, HelbreathServer (pkill/killall: also a
    pattern holding one, 'Server|HelbreathServer')."""
    n = name.strip("'\"")
    if SERVER_PROC_RE.match(basename(n)):
        return True
    if key in ("pkill", "killall"):
        return any(SERVER_PROC_RE.match(part.strip("^$() ")) for part in n.split("|"))
    return False


def _hit(out, ctx, finding):
    ctx["n_launch"] += 1
    out.append(finding)


def _script(script, args, out, ctx, via):
    b = basename(script)
    if b.lower() in EXEMPT_SCRIPTS or TICKET_CLI_RE.search(script.replace("\\", "/")) or any(a[0].lower() in EXEMPT_ARGS for a in args):
        return
    if args and args[0][0].lower() in NON_START_VERBS:
        return                                   # srv_ctl.py stop <pid>: a control call, not a start
    for a in args:
        if _is_path(a[0]) and is_server(a[0]) and not re.search(r"\s", a[0]):
            _hit(out, ctx, {"kind": "script_arg", "binary": a[0], "confidence": MEDIUM, "via": b})
            return
    ctx["scripts"].append({"path": script, "cd": ctx["cd"], "after_copy": ctx["copies"],
                           "stops_before": (ctx["stops"], set(ctx["stop_pids"]))})
    if LAUNCHER_RE.search(b) and LAUNCHER_HINT.search(b):
        ctx["low"].append({"kind": "launcher_name", "binary": "", "confidence": LOW, "via": b})


def resolve(path, cwd, cd=None):
    """Absolute forward-slash path for a script token: /mnt/c/.. and /c/.. become C:/.., a relative
    path joins the last cd (itself joined to cwd). Pure; '' when it cannot be resolved."""
    def norm(p):
        p = (p or "").replace("\\", "/")
        m = re.match(r"^/mnt/([A-Za-z])(/.*)?$", p) or re.match(r"^/([A-Za-z])(/.*)?$", p)
        if m:
            p = m.group(1).upper() + ":" + (m.group(2) or "/")
        return p

    def is_abs(p):
        return bool(re.match(r"^[A-Za-z]:/", p))

    p = norm(path)
    if not p or "$" in p or "%" in p:
        return ""
    if is_abs(p):
        return os.path.normpath(p).replace("\\", "/")
    base = norm(cwd)
    if cd:
        c = norm(cd)
        if "$" in c:
            return ""
        base = c if is_abs(c) else (base.rstrip("/") + "/" + c)
    if not is_abs(base):
        return ""
    return os.path.normpath(base.rstrip("/") + "/" + p).replace("\\", "/")


_PY_STR = re.compile(r"[rRbBuUfF]{0,2}('(?:\\.|[^'\\])*'|\"(?:\\.|[^\"\\])*\")")


def _py_code_lines(lines):
    """Each line with string literals, comments and docstring blocks blanked: a spawn word inside
    a regex or a docstring is not a spawn call."""
    out, in_doc = [], None
    for ln in lines:
        if in_doc:
            if in_doc in ln:
                in_doc = None
            out.append("")
            continue
        s = ln
        for q in ('"""', "'''"):
            if s.count(q) % 2 == 1:
                in_doc = q
                s = s[:s.index(q)]
                break
        s = re.sub(r'"""[^"]*"""|\'\'\'[^\']*\'\'\'', "''", s)
        s = _PY_STR.sub("''", s)
        out.append(s.split("#", 1)[0])
    return out


NON_LAUNCH_PROGS = {"git", "grep", "egrep", "fgrep", "rg", "findstr", "tasklist", "taskkill", "pgrep",
                    "pkill", "wmic", "ls", "dir", "cat", "type", "echo", "file", "ldd", "stat", "head", "tail",
                    "cp", "copy", "mv", "move", "rm", "del", "sha256sum", "certutil", "tar", "diff", "cmp"}
_FIRST_LIT = re.compile(r"""^\s*(?:\w+\s*=\s*)?[\[(]*\s*[rRbBuUfF]{0,2}(["'])(.*?)\1""", re.S)


def _first_arg(code, start):
    """Text of the first argument of the call whose '(' is at code[start]; runs to the end of the
    code when the scan cannot close it (the caller then treats it as naming everything)."""
    depth, quote, i = 0, "", start + 1
    while i < len(code):
        c = code[i]
        if quote:
            if c == "\\":
                i += 1
            elif c == quote:
                quote = ""
        elif c in "\"'":
            quote = c
        elif c in "([{":
            depth += 1
        elif c in ")]}":
            if depth == 0:
                break
            depth -= 1
        elif c == "," and depth == 0:
            break
        i += 1
    return code[start + 1:i]


_PLAIN_LIT = re.compile(r"(?<!\w)[rRbBuU]{0,2}('(?:\\.|[^'\\])*'|\"(?:\\.|[^\"\\])*\")")
_LIT_SHELL = re.compile(r"^\s*(?:\w+\s*=\s*)?[\[(]?[\s,]*[\])]?\s*$")


def _pure_literal(arg):
    """True when the argument is only plain string literals (one string, or a flat list or tuple of
    them): no f-string, name, '+', conditional or call, so its value is what it reads as."""
    return bool(_LIT_SHELL.match(_PLAIN_LIT.sub("", arg)))


def _benign_head(arg):
    """True when the spawn's first argument is a literal command whose program only inspects or
    copies (git, tasklist, taskkill ...), so a server name after it is an operand, not a launch.
    A list form is judged by its first element; a shell string by every segment."""
    m = _FIRST_LIT.match(arg)
    if not m or not _pure_literal(arg):
        return False                             # no literal head, or a computed argument: cannot tell
    lit, listed = m.group(2), bool(re.match(r"\s*(?:\w+\s*=\s*)?[\[(]", arg))
    segs = [lit] if listed else re.split(r"[;&|]+", lit)
    for seg in segs:
        toks = seg.split()
        if not toks:
            continue
        prog = basename(toks[0]).lower()
        prog = prog[:-4] if prog.endswith(".exe") else prog
        if prog not in NON_LAUNCH_PROGS or is_server(toks[0]):
            return False
    return True


def inline_spawns_server(code, live):
    """HH-0197 N2: the server name must sit in the spawn's own first argument, and not behind a
    program that only names it (git grep, tasklist, taskkill /IM). A spawn word without a call
    (Start-Process inside a string) or a first argument with no literal (a variable) cannot be
    judged, so it keeps the old rule: the name anywhere in the code. Returns the name or None."""
    if not SPAWN_RE.search(live) or not SERVER_TEXT_RE.search(code):
        return None
    for m in SPAWN_RE.finditer(code):
        j = m.end()
        while j < len(code) and code[j] in " \t":
            j += 1
        if j >= len(code) or code[j] != "(":
            return SERVER_TEXT_RE.search(code).group(1)
        arg = _first_arg(code, j)
        hit = SERVER_TEXT_RE.search(arg)
        if hit:
            if not _benign_head(arg):
                return hit.group(1)
        elif not _pure_literal(arg):             # computed first argument (+, name, f-string): old rule
            return SERVER_TEXT_RE.search(code).group(1)
    return None


def body_launches(text, name):
    """True when a script body starts a server: shell and PowerShell bodies go through the same
    parser (high findings only); a Python body needs a spawn call within 3 lines after a line that
    names the server binary (or on it)."""
    if not text:
        return False
    ext = os.path.splitext(name.lower())[1]
    if ext == ".py":
        lines = text.splitlines()
        code = _py_code_lines(lines)
        for i, ln in enumerate(code):
            if SPAWN_RE.search(ln) and any(SERVER_TEXT_RE.search(x) for x in lines[max(0, i - 3):i + 1]):
                return True
        return False
    c = classify(text, ext == ".ps1")
    return bool(c) and c["best"] == HIGH


def _prog(toks, ps, depth, out, ctx):
    if not toks:
        return
    head = toks[0][0]
    raw0 = toks[0][1]
    key = _key(head)
    rest = toks[1:]
    if head == "&" or (ps and head == "."):
        if rest:                                 # the operand runs even when it is a quoted string
            rest = [(rest[0][0], rest[0][0])] + rest[1:]
        return _prog(rest, ps, depth, out, ctx)
    if ps and raw0[:1] in "'\"":
        return                                   # a bare string is a value in PowerShell
    if is_server(head):
        if not any(t[0].lower() in EXEMPT_ARGS for t in rest):
            _hit(out, ctx, {"kind": "direct", "binary": head, "confidence": HIGH})
        return
    if SCRIPT_HEAD_RE.search(head):              # ./go.sh, .\go.ps1, run.bat: read like any script run
        return _script(head, rest, out, ctx, "direct")
    if key in ("cd", "set-location", "sl", "pushd", "chdir"):
        args = [t[0] for t in rest if not t[0].startswith("-")]
        if args:
            ctx["cd"] = args[0] if not ctx["cd"] or re.match(r"^([A-Za-z]:|/)", args[0].replace("\\", "/")) \
                else ctx["cd"].rstrip("/\\") + "/" + args[0]
        return
    if key == "script":                          # util-linux script -qfc 'CMD' /dev/null
        for i, t in enumerate(rest):
            o = t[0]
            if o.startswith("-") and not o.startswith("--") and "c" in o[1:] and i + 1 < len(rest):
                out.extend(analyze(rest[i + 1][0], False, depth + 1, ctx))
                return
            if o == "--command" and i + 1 < len(rest):
                out.extend(analyze(rest[i + 1][0], False, depth + 1, ctx))
                return
        return
    if key in STOP_PROGS:
        if not ctx["n_launch"]:
            _stop_target(key, rest, ctx)
        return
    if key in COPY_PROGS:
        if any(is_server(t[0]) or basename(t[0]).lower() in ("srv", "srvl") for t in rest):
            ctx["copies"] = True
        return
    if key in ("start-process", "saps") or (key == "start" and ps):
        return _start_process(rest, ps, depth, out, ctx)
    if key == "start":                           # cmd.exe start ["title"] [/opts] program
        pos = [t for t in rest if not t[0].startswith("/")]
        for t in pos[:2]:
            if is_server(t[0]):
                _hit(out, ctx, {"kind": "cmd_start", "binary": t[0], "confidence": HIGH})
                return
        return
    if key in ("invoke-item", "ii"):
        if rest and is_server(rest[0][0]):
            _hit(out, ctx, {"kind": "invoke_item", "binary": rest[0][0], "confidence": HIGH})
        return
    if key == "cmd":
        for i, t in enumerate(rest):
            if t[0].lower() in ("/c", "/k"):
                out.extend(analyze(_join(rest[i + 1:]), False, depth + 1, ctx))
                return
        return
    if key in PWSH:
        i = 0
        while i < len(rest):
            o = rest[i][0].lower()
            if o in ("-command", "-c", "-co", "-com", "-comm"):
                out.extend(analyze(_join(rest[i + 1:]), True, depth + 1, ctx))
                return
            if o in ("-file", "-f", "-fi", "-fil"):
                if i + 1 < len(rest):
                    _script(rest[i + 1][0], rest[i + 2:], out, ctx, "powershell")
                return
            if o in PS_VALUE_OPTS:
                i += 2
                continue
            if o.startswith("-"):
                i += 1
                continue
            out.extend(analyze(_join(rest[i:]), True, depth + 1, ctx))
            return
        return
    if key in SHELLS:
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
                    out.extend(analyze(rest[i + 1][0], False, depth + 1, ctx))
                return
            if o.startswith("-") or o.startswith("+"):
                i += 1
                continue
            break
        if i < len(rest):
            _script(rest[i][0], rest[i + 1:], out, ctx, key)
        return
    if key == "wsl":
        i = 0
        while i < len(rest):
            o = rest[i][0].lower()
            if o in WSL_ADMIN:
                return
            if o in ("-e", "--exec"):
                return _prog(rest[i + 1:], False, depth + 1, out, ctx)
            if o == "--":
                out.extend(analyze(_join(rest[i + 1:]), False, depth + 1, ctx))
                return
            if o in WSL_VALUE_OPTS:
                i += 2
                continue
            if o.startswith("-"):
                i += 1
                continue
            out.extend(analyze(_join(rest[i:]), False, depth + 1, ctx))
            return
        return
    if key in ("gdb", "lldb"):
        texts = [t[0] for t in rest]
        if "--args" in texts:
            return _prog(rest[texts.index("--args") + 1:], ps, depth + 1, out, ctx)
        i = 0
        while i < len(rest):
            o = rest[i][0].lower()
            if o in GDB_ATTACH:
                return
            if o in GDB_VALUE_OPTS:
                i += 2
                continue
            if o.startswith("-"):
                i += 1
                continue
            if is_server(rest[i][0]):
                _hit(out, ctx, {"kind": "debugger", "binary": rest[i][0], "confidence": HIGH})
            return
        return
    if key == "timeout":
        i = 0
        while i < len(rest) and rest[i][0].startswith("-"):
            i += 2 if rest[i][0] in ("-s", "-k", "--signal", "--kill-after") else 1
        if not ps:                               # POSIX: drop the duration; PowerShell timeout waits
            return _prog(rest[i + 1:], ps, depth + 1, out, ctx)
        return
    if key in SIMPLE_WRAPPERS:
        i = 0
        while i < len(rest) and (rest[i][0].startswith("-") or re.match(r"^[A-Za-z_]\w*=", rest[i][0])):
            i += 1
        return _prog(rest[i:], ps, depth + 1, out, ctx)
    if key in PYS:
        i = 0
        while i < len(rest):
            o = rest[i][0]
            if o in ("-c", "-e", "--eval"):
                code = rest[i + 1][0] if i + 1 < len(rest) else ""
                live = "\n".join(_py_code_lines(code.splitlines())) if key != "node" else code
                b = inline_spawns_server(code, live)       # name in the spawn's first argument
                if b:
                    _hit(out, ctx, {"kind": "inline_spawn", "binary": b, "confidence": MEDIUM})
                return
            if o == "-m":
                if i + 1 < len(rest):
                    _script(rest[i + 1][0], rest[i + 2:], out, ctx, key)
                return
            if o in ("-X", "-W", "-Q"):
                i += 2
                continue
            if o.startswith("-"):
                i += 1
                continue
            _script(o, rest[i + 1:], out, ctx, key)
            return
        return


def _start_process(rest, ps, depth, out, ctx):
    target, args, i = None, [], 0
    while i < len(rest):
        v = rest[i][0]
        o = v.lower()
        if o.startswith("-") and len(o) > 1:
            name, _, inline = o.partition(":")
            if name in ("-filepath", "-fi", "-fil", "-file", "-filep", "-path", "-pspath", "-literalpath"):
                target = v.split(":", 1)[1] if inline else (rest[i + 1][0] if i + 1 < len(rest) else None)
                i += 1 if inline else 2
                continue
            if name in ("-argumentlist", "-args", "-arg", "-argumentl"):
                if not inline and i + 1 < len(rest):
                    args.append(rest[i + 1])
                i += 1 if inline else 2
                continue
            i += 1 if (name in SP_SWITCHES or inline) else 2
            continue
        if target is None:
            target = v
        else:
            args.append(rest[i])
        i += 1
    if not target:
        return
    if is_server(target):
        _hit(out, ctx, {"kind": "start_process", "binary": target, "confidence": HIGH})
        return
    tk = _key(target)
    if tk in SHELLS | PWSH | {"wsl", "cmd"} | PYS:
        inner = " ".join(a[0] for a in args)
        if SERVER_TEXT_RE.search(inner):
            _hit(out, ctx, {"kind": "start_process_wrapped", "binary": SERVER_TEXT_RE.search(inner).group(1),
                        "confidence": MEDIUM, "via": basename(target)})


# ---- judgement -------------------------------------------------------------------------------

def classify(cmd, ps, read_script=None, cwd=None):
    """{findings, best, stops_first} for one shell command, or None when nothing starts a server.
    read_script(abs_path) -> text or None lets a script run be judged by its body (the live hook
    reads the disk, the replay the transcripts' Writes); without it the function is pure."""
    if not isinstance(cmd, str):
        return None
    if not (SERVER_TEXT_RE.search(cmd) or PREFILTER_SCRIPT_RE.search(cmd)
            or (read_script and SCRIPT_EXT_RE.search(cmd))):
        return None
    ctx = new_ctx()
    found = analyze(cmd, ps, 0, ctx)
    clean = set()                                # scripts whose body was read and starts nothing
    if not found and read_script:
        for s in ctx["scripts"][:3]:
            ap = resolve(s["path"], cwd, s["cd"])
            text = read_script(ap) if ap else None
            if text and body_launches(text, basename(ap)):
                found.append({"kind": "script_body", "binary": "", "confidence": MEDIUM,
                              "via": basename(s["path"])})
                ctx["stops"], ctx["stop_pids"] = s["stops_before"]
                break
            if text:
                clean.add(basename(s["path"]))
    if not found:
        low = [f for f in ctx["low"] if f["via"] not in clean]
        after = [s for s in ctx["scripts"] if s["after_copy"] and basename(s["path"]) not in clean
                 and not basename(s["path"]).lower().startswith(NOT_LAUNCHER_PREFIX)]
        if after and not low:
            low.append({"kind": "script_after_copy", "binary": "", "confidence": LOW,
                        "via": basename(after[0]["path"])})
        if not low:
            return None
        found = low
    rank = {HIGH: 0, MEDIUM: 1, LOW: 2}
    found.sort(key=lambda f: rank[f["confidence"]])
    return {"findings": found[:6], "best": found[0]["confidence"], "stops_first": ctx["stops"],
            "stop_pids": sorted(ctx["stop_pids"]), "n_launch": ctx["n_launch"]}


def judge(cls, subagent, running):
    """The row fields for a classified launch. running: [(pid, path)] or None (not counted)."""
    if not cls:
        return None
    strong = cls["best"] in (HIGH, MEDIUM)
    stopped = set(cls.get("stop_pids") or [])
    left = [r for r in (running or []) if r[0] not in stopped]   # servers this call does not stop
    double = (not subagent and strong and bool(left) and not cls["stops_first"])
    would = (subagent and strong) or double
    binary = next((f["binary"] for f in cls["findings"] if f["binary"]), "")
    if subagent:
        msg = MSG_SUB % (basename(binary) or "a server")
    elif double:
        msg = MSG_MAIN % ", ".join("PID %s" % p for p, _ in left[:3])
    else:
        msg = ""
    return {"rule": RULE_ID, "kinds": sorted({f["kind"] for f in cls["findings"]}),
            "confidence": cls["best"], "binary": binary[-160:], "subagent": bool(subagent),
            "stops_first": cls["stops_first"], "stop_pids": sorted(stopped)[:10],
            "n_launch": cls.get("n_launch", 0),
            "running": [[p, path[-160:]] for p, path in (running or [])][:5],
            "counted": running is not None, "would_deny": bool(would),
            "reason": "subagent" if (subagent and strong) else ("double" if double else ""),
            "message": msg}


def message(row):
    return row.get("message") or ""


# ---- self-test -------------------------------------------------------------------------------

# (name, ps, command, expected best confidence or None, expected first kind or None)
SELF_TEST = [
    # must fire
    ("ps Start-Process scratch copy", True,
     r"""$d='C:\p\.claude\scratch\editor\hh0191\probe'; $p=Start-Process -FilePath "$d\Server.exe" -WorkingDirectory $d -PassThru -WindowStyle Hidden""",
     HIGH, "start_process"),
    ("ps Start-Process game/server", True,
     r"""$p = Start-Process -FilePath "C:\p\game\server\Server.exe" -WorkingDirectory "C:\p\game\server" -PassThru; Start-Sleep -Seconds 8""",
     HIGH, "start_process"),
    ("ps Start-Process positional", True, r"Start-Process C:\p\game\server\Server.exe", HIGH, "start_process"),
    ("ps start alias", True, r"start .\Server.exe", HIGH, "start_process"),
    ("ps Start-Process -FilePath:", True, r"Start-Process -FilePath:C:\p\Server.exe -PassThru", HIGH, "start_process"),
    ("ps call operator quoted", True, r"""& "C:\p\game\server\Server.exe" """, HIGH, "direct"),
    ("ps call operator var", True, r"& $d\Server.exe", HIGH, "direct"),
    ("ps dot-backslash", True, r"Set-Location C:\p\game\server; .\Server.exe", HIGH, "direct"),
    ("ps restart in one call", True,
     r"""Stop-Process -Id 25992 -Confirm:$false; Start-Sleep 2; $p=Start-Process -FilePath "$d\Server.exe" -PassThru""",
     HIGH, "start_process"),
    ("ps paren Start-Process", True, r"""$s = (Start-Process -FilePath "$r\game\server\Server.exe" -PassThru)""", HIGH, "start_process"),
    ("ps Diagnostics.Process", True, r"""[System.Diagnostics.Process]::Start("C:\p\Server.exe")""", HIGH, "net_process_start"),
    ("ps powershell -Command", True, r"""powershell -NoProfile -Command "& 'C:\p\Server.exe'" """, HIGH, "direct"),
    ("ps Start-Process wsl", True, r"""Start-Process wsl -ArgumentList "-e /mnt/c/p/bin/server/Debug/HelbreathServer" """, MEDIUM, "start_process_wrapped"),
    ("bash dot-slash", False, r"cd /c/p/.claude/scratch/editor/hh-0149/srv_r && ./Server.exe > console.txt 2>&1; echo $?", HIGH, "direct"),
    ("bash cp then run", False,
     r"cd /c/p/.claude/scratch/editor/hh-0149 && cp ../../../../bin/server/Debug/Server.exe srv_r/Server.exe && cd srv_r && ./Server.exe > c.txt 2> e.txt",
     HIGH, "direct"),
    ("bash background", False, r"./Server.exe & sleep 5; tail log", HIGH, "direct"),
    ("bash quoted path", False, r'''"C:/p/game/server/Server.exe" > out.txt 2>&1 &''', HIGH, "direct"),
    ("bash timeout", False, r"timeout 60 ./Server.exe", HIGH, "direct"),
    ("bash nohup env", False, r"nohup env A=1 ./HelbreathServer >/dev/null 2>&1 &", HIGH, "direct"),
    ("bash cmd /c start", False, r'''cmd /c start "" "C:\p\Server.exe"''', HIGH, "cmd_start"),
    ("wsl -e direct", True, r"wsl -e /mnt/c/p/bin/server/Debug/HelbreathServer", HIGH, "direct"),
    ("wsl bash -lc cd and run", True, r'''wsl -d Ubuntu -- bash -lc "cd /mnt/c/p/game/server && ./HelbreathServer > o.log 2>&1 &"''', HIGH, "direct"),
    ("wsl bash -c nested quotes", False, r'''wsl.exe -e bash -c 'cd /x && nohup ./HelbreathServer &' ''', HIGH, "direct"),
    ("wsl gdb --args", False, r'''wsl -e bash -lc "gdb -batch -ex run --args /mnt/c/p/bin/server/Debug/HelbreathServer"''', HIGH, "direct"),
    ("wsl gdb plain", False, r'''wsl -e gdb -q -ex run /mnt/c/p/HelbreathServer''', HIGH, "debugger"),
    ("wsl script with binary arg", True,
     r"wsl -e bash /mnt/c/p/.claude/scratch/editor/hh-0155/run_linux.sh /mnt/c/p/bin/server/Debug/HelbreathServer gdb 2>&1 | Select-Object -Last 14",
     MEDIUM, "script_arg"),
    ("wsl python script with binary arg", True,
     r'''wsl bash -lc "cd /mnt/c/p && python3 .claude/scratch/editor/hh0145/shutdown_only_linux.py /mnt/c/p /mnt/c/p/bin/server/Debug/HelbreathServer --gdb"''',
     MEDIUM, "script_arg"),
    ("wsl copy chmod then script", True,
     r'''Copy-Item C:\p\bin\server\Debug\HelbreathServer C:\p\.claude\scratch\editor\hh-0144-g6\srvl\; wsl -e bash -c "chmod +x /mnt/c/p/x/srvl/HelbreathServer; bash /mnt/c/p/x/linux_run.sh /mnt/c/p/x/srvl; pgrep -x HelbreathServer || echo none"''',
     LOW, "launcher_name"),
    ("wsl launcher name only", True, r"wsl sh /mnt/c/p/.claude/scratch/editor/hh0192/run_linux.sh", LOW, "launcher_name"),
    ("python inline Popen", False, r'''python -c "import subprocess; subprocess.Popen([r'C:\p\Server.exe'])"''', MEDIUM, "inline_spawn"),
    ("comment then real launch", False, "# Server.exe is next\n./Server.exe", HIGH, "direct"),
    # must not fire
    ("grep for the name", False, r"tasklist | grep -i 'game_x64\|server.exe'", None, None),
    ("ps Get-Process", True, r"Get-Process -Name Server -ErrorAction SilentlyContinue | Select-Object Id, StartTime", None, None),
    ("ps Get-CimInstance filter", True, r'''Get-CimInstance Win32_Process -Filter "Name='Server.exe'" | Select-Object ProcessId''', None, None),
    ("ps Stop-Process", True, r"Stop-Process -Id 31008 -Confirm:$false; taskkill /IM Server.exe /F", None, None),
    ("ps build server", True, r"powershell -ExecutionPolicy Bypass -File sources\build.ps1 -Target Server -Config Debug -NoDeploy | Select-Object -Last 3", None, None),
    ("bash build linux server", False, r'''wsl -e bash -lc "cd /mnt/c/p && ./Sources/build_server_linux.sh > s.log 2>&1; echo rc=$?"; grep -E 'Built target HelbreathServer' s.log''', None, None),
    ("ps copy the exe", True, r"Copy-Item C:\p\bin\server\Debug\Server.exe C:\p\.claude\scratch\editor\x\srv\Server.exe", None, None),
    ("bash cp the exe", False, r"cp bin/server/Debug/Server.exe .claude/scratch/x/Server.exe && ls -la .claude/scratch/x", None, None),
    ("ps assignment string", True, r"""$exe = "C:\p\game\server\Server.exe"; Test-Path $exe""", None, None),
    ("ps assignment no space", True, r"""$s='C:\p\game\server\Server.exe'; Get-Item $s""", None, None),
    ("ps bare string", True, r'''"C:\p\game\server\Server.exe"''', None, None),
    ("wsl pgrep", True, r'''wsl -e bash -c "pgrep -x HelbreathServer || echo none"''', None, None),
    ("wsl kill", True, r"wsl kill 73492; Start-Sleep -Seconds 2; wsl pgrep -a HelbreathServer", None, None),
    ("echo with name", False, r'''echo "Built target HelbreathServer, Server.exe ok" >> notes.txt''', None, None),
    ("dumpbin", False, r'''"$D" /nologo /headers Server.exe | head''', None, None),
    ("ldd file", False, r"ldd ./HelbreathServer; file bin/server/Debug/HelbreathServer", None, None),
    ("python grep tool", False, r"python .claude/tools/grep.py HelbreathServer sources/server", None, None),
    ("python inline read", False, r'''python -c "import json; print(open('Server.exe.log').read())"''', None, None),
    ("gdb attach", False, r"gdb -p 1234 ./HelbreathServer", None, None),
    ("git commit text", False, r'''git commit -q -m "Stop Server.exe from ./Server.exe crash"''', None, None),
    ("redirect target named server", False, r"echo x > Server.exe.txt", None, None),
    ("deploy dry run", True, r"python sources/build_tools/deploy.py --target server --dry-run", None, None),
    ("make_srv script", True, r"python C:\p\.claude\scratch\editor\hh0175\make_srv.py", None, None),
    ("ps timeout is a wait", True, r"timeout 5 Server.exe", None, None),
    ("brace var path", False, r"cp ${D}/Server.exe ${D}/bak/", None, None),
]

SELF_TEST += [
    ("script -qfc in a body", False, r"( sleep 5; echo x ) | script -qfc 'echo $$ > hs.pid; exec ./HelbreathServer' /dev/null > c.txt", HIGH, "direct"),
    ("timeout script -qfc", False, r"timeout 150 script -qfc ./HelbreathServer /dev/null > o 2>&1", HIGH, "direct"),
    ("ps Start-Process Join-Path", True, r'''$p = Start-Process -FilePath (Join-Path $server "Server.exe") -WorkingDirectory $server -PassThru''', HIGH, "start_process"),
    ("product template check exempt", False, r"python sources/build_tools/check_server_template.py bin/server/Debug/Server.exe; echo rc=$?", None, None),
    ("template dump arg exempt", False, r"./Server.exe --write-config-template build/x/server.json", None, None),
    ("copy after build only", True,
     r"powershell -ExecutionPolicy Bypass -File sources\build.ps1 -Target Server -NoDeploy; Copy-Item C:\p\bin\server\Debug\Server.exe C:\p\.claude\scratch\x\srv_probe_Server.exe",
     None, None),
    ("make_srv then copy, nothing run", True,
     r'''python "$s\make_srv.py" linux; Copy-Item C:\p\bin\server\Debug\HelbreathServer "$s\linux\HelbreathServer"''', None, None),
]

SELF_TEST += [
    ("bash backslash continuation", False, "cmp bin/server/Debug/Server.exe \\\n  .claude/scratch/x/Server.exe && echo same", None, None),
    ("bash continuation CRLF", False, "cp bin/server/Debug/Server.exe \\\r\n  x/Server.exe", None, None),
    ("ps backtick continuation", True, "Copy-Item C:\\p\\bin\\Server.exe `\n  C:\\p\\x\\Server.exe", None, None),
    ("ps trailing comma continuation", True, "Remove-Item C:\\p\\a\\gamedata.db,\n  C:\\p\\a\\Server.exe -Force", None, None),
    ("bash heredoc body is data", False, "cat > notes.txt <<'EOF'\n./Server.exe is started by the coordinator\nEOF\necho done", None, None),
    ("bash heredoc then real launch", False, "cat > n.txt <<EOF\nhello\nEOF\n./Server.exe > o.txt 2>&1", HIGH, "direct"),
    ("bash heredoc dash tabs", False, "cat <<-END\n\t./HelbreathServer\n\tEND\nls", None, None),
    ("ps here-string is data", True, "$t = @'\n& .\\Server.exe\n'@\nSet-Content x.txt $t", None, None),
    ("bash if then launch", False, "if [ -f Server.exe ]; then ./Server.exe; fi", HIGH, "direct"),
    ("bash loop do launch", False, "for i in 1 2; do ./Server.exe --port $i; done", HIGH, "direct"),
    ("bash negated launch", False, "! ./Server.exe", HIGH, "direct"),
]

SELF_TEST += [
    ("S2: prose argument naming a server path", False,
     r'''python .claude/tools/tickets/tickets.py comment HH-1 --body "agent must not run ./Server.exe"''', None, None),
    ("python -c: spawn words only inside string data", False,
     r'''python -B -c ' import sys; from rules.execute import s1_one_server_coordinator as s1
body={"C:/p/go.py":"import subprocess\nsubprocess.Popen([\"Server.exe\"])\n"}
print(s1.classify("python go.py", False, read_script=body.get, cwd="C:/p")) ' ''', None, None),
    ("S2: ps prose argument", True,
     r'''python .claude\tools\tickets\author.py --title "never start C:\p\game\server\Server.exe from an agent"''', None, None),
]

SELF_TEST += [
    # HH-0197 N1: the ticket CLIs take prose; a server path in a body or comment is not a launch
    ("N1: tickets.py comment naming a server path", False, "python .claude/tools/tickets/tickets.py comment HH-1 game/server/Server.exe", None, None),
    ("N1: author.py title naming a server path", False, "python .claude/tools/tickets/author.py --title ./HelbreathServer", None, None),
    ("N1: tickets.py bare name, ps", True, r"python tickets.py comment HH-1 C:\p\game\server\Server.exe", None, None),
    ("N1: other script with a server path still fires", False, "python .claude/tools/other.py game/server/Server.exe", MEDIUM, "script_arg"),
    ("N1: scratch author.py outside tickets/ still fires", False, "python .claude/scratch/x/author.py game/server/Server.exe", MEDIUM, "script_arg"),
    ("N1: tickets/ look-alike file still fires", False, "python .claude/scratch/tickets_x/mytickets.py game/server/Server.exe", MEDIUM, "script_arg"),
    # HH-0197 N2: the spawn must run the server, not a program that merely names it
    ("N2: spawn git grep naming the server", False,
     r'''python -c "import subprocess; subprocess.run(['git','grep','-n','x','game/server/Server.exe'])"''', None, None),
    ("N2: spawn tasklist filter", False,
     r'''python -c "import subprocess; subprocess.run(['tasklist','/FI','IMAGENAME eq Server.exe'])"''', None, None),
    ("N2: spawn taskkill /IM string", False,
     r'''python -c "import os; os.system('taskkill /F /IM Server.exe')"''', None, None),
    ("N2: spawn shell pipeline of inspectors", False,
     r'''python -c "import os; os.system('tasklist | grep -i server.exe')"''', None, None),
    ("N2: spawn of another program, name in a later call", False,
     r'''python -c "import subprocess; subprocess.run(['ls']); print('Server.exe')"''', None, None),
    ("N2: list form launch", False, r'''python -c "import subprocess; subprocess.Popen(['game/server/Server.exe'])"''', MEDIUM, "inline_spawn"),
    ("N2: list form launch with args", False,
     r'''python -c "import subprocess; subprocess.Popen([r'C:\p\Server.exe', '--port', '9'], cwd='C:/p')"''', MEDIUM, "inline_spawn"),
    ("N2: string form launch", False, r'''python -c "import os; os.system('start Server.exe')"''', MEDIUM, "inline_spawn"),
    ("N2: cmd /c wrapper launch", False,
     r'''python -c "import subprocess; subprocess.Popen(['cmd','/c','start','Server.exe'])"''', MEDIUM, "inline_spawn"),
    ("N2: inspector then launch in one string", False,
     r'''python -c "import os; os.system('git status && ./Server.exe')"''', MEDIUM, "inline_spawn"),
    ("N2: variable first argument keeps old rule", False,
     r'''python -c "import subprocess; exe='Server.exe'; subprocess.Popen([exe])"''', MEDIUM, "inline_spawn"),
    ("N2: Start-Process inside a powershell string", False,
     r'''python -c "import subprocess; subprocess.run(['powershell','-c','Start-Process Server.exe'])"''', MEDIUM, "inline_spawn"),
    ("N2: launch after a harmless spawn", False,
     r'''python -c "import subprocess; subprocess.run(['git','status']); subprocess.Popen(['Server.exe'])"''', MEDIUM, "inline_spawn"),
    ("N2: mixed literal plus variable first argument", False,
     r'''python -c "import subprocess; n='Server.exe'; subprocess.Popen(['./'+n])"''', MEDIUM, "inline_spawn"),
    ("N2: f-string first argument", False,
     r'''python -c "import subprocess; n='Server.exe'; subprocess.Popen(f'./{n}')"''', MEDIUM, "inline_spawn"),
    ("N2: git list concatenated with the server", False,
     r'''python -c "import subprocess; subprocess.Popen(['git'] + ['Server.exe'])"''', MEDIUM, "inline_spawn"),
    ("N2: conditional first argument", False,
     r'''python -c "import subprocess; x=1; subprocess.Popen('git status' if x else 'Server.exe')"''', MEDIUM, "inline_spawn"),
    ("N2: find -exec can launch", False,
     r'''python -c "import subprocess; subprocess.run(['find','.','-exec','Server.exe','{}',';'])"''', MEDIUM, "inline_spawn"),
    ("N2: computed inspector argument, no server name", False,
     r'''python -c "import subprocess; subprocess.run(['git','status']); subprocess.run(['ls'])"''', None, None),
    ("N2: path dir named git is still a launch", False,
     r'''python -c "import subprocess; subprocess.Popen(['C:/git/Server.exe'])"''', MEDIUM, "inline_spawn"),
]

# (name, ps, command, expected stops_first, expected stop_pids)
STOP_TEST = [
    ("stop by literal PID is recorded, not a blanket restart", True,
     "Stop-Process -Id 31008 -Confirm:$false; $p=Start-Process -FilePath C:\\p\\Server.exe -PassThru", False, [31008]),
    ("stop by name Server is a restart", True, "Stop-Process -Name Server; Start-Process C:\\p\\Server.exe", True, []),
    ("stop a client by name is not", True, "Stop-Process -Name Game_x64_win -Force; Start-Process C:\\p\\Server.exe", False, []),
    ("stop a variable target counts as restart", True,
     "Stop-Process -Id $s.ProcessId -Confirm:$false; Start-Process C:\\p\\Server.exe", True, []),
    ("pipeline stop counts as restart", True, "Get-Process Server | Stop-Process; Start-Process C:\\p\\Server.exe", True, []),
    ("start then stop is not", True,
     "$p=Start-Process -FilePath C:\\p\\Server.exe -PassThru; Start-Sleep 5; Stop-Process -Id 77", False, []),
    ("git bash taskkill //IM Server.exe", False, "taskkill //IM Server.exe //F; ./Server.exe &", True, []),
    ("taskkill a client image", False, "taskkill /IM Game_x64_win.exe /F; ./Server.exe &", False, []),
    ("taskkill /PID", False, "taskkill /PID 4242 /F; ./Server.exe &", False, [4242]),
    ("kill a PID then run in bash", False, "kill 42; ./Server.exe &", False, [42]),
    ("pkill server pattern", False, "pkill -f 'Server|HelbreathServer'; ./HelbreathServer &", True, []),
    ("run then kill in bash", False, "./Server.exe & sleep 3; kill %1", False, []),
]

# (name, ps, command, cwd, {abs path: body}, expected best, expected first kind)
SCRIPT_TEST = [
    ("sh body exec", True, r"wsl sh /mnt/c/p/.claude/scratch/e/hh0192/run_linux.sh", "C:/p",
     {"C:/p/.claude/scratch/e/hh0192/run_linux.sh": "cd \"$D\"\nchmod +x ./HelbreathServer\nexec ./HelbreathServer > \"$D/stdout.txt\" 2>&1 < /dev/null\n"},
     MEDIUM, "script_body"),
    ("py body Popen near name", True, r"python .claude\scratch\e\hh0145\boot_it.py $r 25 boot1.log", "C:/p",
     {"C:/p/.claude/scratch/e/hh0145/boot_it.py": 'import subprocess\nexe = run_dir / "Server.exe"\nproc = subprocess.Popen([str(exe)], cwd=str(run_dir))\n'},
     MEDIUM, "script_body"),
    ("py body name far from spawn", False, r"python tools/probe.py bin/x", "C:/p",
     {"C:/p/tools/probe.py": '"""Use: probe.py bin/server/Debug/Server.exe"""\nimport subprocess\n\n\n\n\nsubprocess.run(["git", "status"])\n'},
     None, None),
    ("ps1 body Join-Path", True, r"powershell -ExecutionPolicy Bypass -File .claude\scratch\c\go.ps1; Start-Sleep 6", "C:/p",
     {"C:/p/.claude/scratch/c/go.ps1": '$server = "C:\\p\\game\\server"\n$p = Start-Process -FilePath (Join-Path $server "Server.exe") -WorkingDirectory $server -PassThru\n'},
     MEDIUM, "script_body"),
    ("cd then relative script", False, r"cd /c/p/.claude/scratch/e/x && bash ./go.sh", "C:/elsewhere",
     {"C:/p/.claude/scratch/e/x/go.sh": "nohup ./Server.exe > out 2>&1 &\n"}, MEDIUM, "script_body"),
    ("py body: spawn word only in a regex string", False, r"python .claude/scratch/h/replay.py --fired", "C:/p",
     {"C:/p/.claude/scratch/h/replay.py": 'CAND = re.compile(r"(server\\.exe|helbreathserver)")\nRUNISH = re.compile(r"Start-Process|Popen|subprocess.run")\n# Popen(Server.exe) in a comment\n'},
     None, None),
    ("py body: spawn word only in a docstring", False, r"python x.py", "C:/p",
     {"C:/p/x.py": '"""Reads Server.exe logs.\nNever calls subprocess.Popen itself.\n"""\nimport json\n'}, None, None),
    ("stop verb to a control script", False, r"python tools/srv_ctl.py stop 9732 60", "C:/p",
     {"C:/p/tools/srv_ctl.py": 'import subprocess\np = subprocess.Popen([os.path.join(folder, "Server.exe")])\n'}, None, None),
    ("start verb to a control script", False, r"python tools/srv_ctl.py start C:/p/srv c4", "C:/p",
     {"C:/p/tools/srv_ctl.py": 'import subprocess\np = subprocess.Popen([os.path.join(folder, "Server.exe")])\n'}, MEDIUM, "script_body"),
    ("S3: bash ./go.sh with no interpreter", False, r"cd /c/p/.claude/scratch/e && ./go.sh", "C:/p",
     {"C:/p/.claude/scratch/e/go.sh": "exec ./HelbreathServer > out 2>&1\n"}, MEDIUM, "script_body"),
    ("S3: ps .\\go.ps1 with no interpreter", True, r"Set-Location C:\p\.claude\scratch\e; .\go.ps1 -Tag a", "C:/p",
     {"C:/p/.claude/scratch/e/go.ps1": '$p = Start-Process -FilePath "$PSScriptRoot\\Server.exe" -PassThru\n'}, MEDIUM, "script_body"),
    ("S3: ps & quoted script", True, r'''& "C:\p\.claude\scratch\e\go.ps1"''', "C:/p",
     {"C:/p/.claude/scratch/e/go.ps1": "& .\\Server.exe\n"}, MEDIUM, "script_body"),
    ("S3: cmd /c run.bat", True, r"cmd /c C:\p\.claude\scratch\e\run.bat", "C:/p",
     {"C:/p/.claude/scratch/e/run.bat": '@echo off\r\nstart "" "%~dp0Server.exe"\r\n'}, MEDIUM, "script_body"),
    ("S3: direct client script stays silent", False, r"./run_client.sh", "C:/p",
     {"C:/p/run_client.sh": "exec ./Game_x64_linux\n"}, None, None),
    ("S3: direct script with server path arg", False, r"./run_linux.sh /mnt/c/p/bin/server/Debug/HelbreathServer", "C:/p",
     {}, MEDIUM, "script_arg"),
    ("launcher name with clean body", True, r"wsl sh /mnt/c/p/run_linux.sh", "C:/p",
     {"C:/p/run_linux.sh": "cd /mnt/c/p && ./Game_x64_linux --mute\n"}, None, None),
    ("launcher name, body unreadable", True, r"wsl sh /mnt/c/p/run_linux.sh", "C:/p", {}, LOW, "launcher_name"),
    ("client launcher body", True, r"python C:\p\.claude\scratch\e\run_client.py", "C:/p",
     {"C:/p/.claude/scratch/e/run_client.py": 'import subprocess\nsubprocess.Popen(["Game_x64_win.exe"])\n'}, None, None),
]

JUDGE_TEST = [
    # (name, subagent, running, stops_first, expected would_deny, expected reason)
    ("subagent high", True, None, False, True, "subagent"),
    ("main none running", False, [], False, False, ""),
    ("main one running", False, [(42, "C:/p/game/server/Server.exe")], False, True, "double"),
    ("main restart in one call", False, [(42, "C:/p/game/server/Server.exe")], True, False, ""),
]


def run_self_test():
    out = []
    for name, ps, cmd, want_best, want_kind in SELF_TEST:
        c = classify(cmd, ps)
        got_best = c["best"] if c else None
        got_kind = c["findings"][0]["kind"] if c else None
        ok = got_best == want_best and got_kind == want_kind
        out.append(("classify: " + name, ok, "" if ok else "got %r/%r want %r/%r" % (got_best, got_kind, want_best, want_kind)))
    for name, ps, cmd, cwd, files, want_best, want_kind in SCRIPT_TEST:
        c = classify(cmd, ps, read_script=files.get, cwd=cwd)
        got_best = c["best"] if c else None
        got_kind = c["findings"][0]["kind"] if c else None
        ok = got_best == want_best and got_kind == want_kind
        out.append(("script: " + name, ok, "" if ok else "got %r/%r want %r/%r" % (got_best, got_kind, want_best, want_kind)))
    for name, ps, cmd, want, want_pids in STOP_TEST:
        c = classify(cmd, ps)
        ok = bool(c) and c["stops_first"] == want and c["stop_pids"] == want_pids
        out.append(("stops: " + name, ok, repr(c)[:200]))
    srv = [(31008, "C:/p/game/server/Server.exe")]
    for name, cmd, want in (
            ("restart by the server's own PID is not a double", "Stop-Process -Id 31008; Start-Process C:\\p\\Server.exe", False),
            ("stopping a client's PID still leaves a double", "Stop-Process -Id 555; Start-Process C:\\p\\Server.exe", True),
            ("stopping a client by name still leaves a double", "Stop-Process -Name Game_x64_win; Start-Process C:\\p\\Server.exe", True)):
        r = judge(classify(cmd, True), False, srv)
        out.append(("judge: " + name, r["would_deny"] == want and (r["reason"] == "double") == want, repr(r)[:200]))
    two = classify("./Server.exe & ./Server.exe &", False)
    out.append(("classify: n_launch counts two launches", bool(two) and two["n_launch"] == 2, repr(two)[:150]))
    sb = classify("bash go.sh; kill 7", False, read_script={"C:/p/go.sh": "./Server.exe &\n"}.get, cwd="C:/p")
    out.append(("stops: script launch then kill is not a restart", bool(sb) and not sb["stops_first"], repr(sb)[:200]))
    out.append(("resolve: wsl mount path", resolve("/mnt/c/p/a.sh", "C:/x") == "C:/p/a.sh", resolve("/mnt/c/p/a.sh", "C:/x")))
    out.append(("resolve: variable path is unresolved", resolve("$D/a.sh", "C:/x") == "", ""))
    base = {"findings": [{"kind": "start_process", "binary": "C:/p/Server.exe", "confidence": HIGH}], "best": HIGH}
    for name, sub, running, stops, want, reason in JUDGE_TEST:
        r = judge(dict(base, stops_first=stops), sub, running)
        ok = r["would_deny"] == want and r["reason"] == reason and (bool(r["message"]) == want)
        out.append(("judge: " + name, ok, "" if ok else repr(r)))
    low = judge({"findings": [{"kind": "launcher_name", "binary": "", "confidence": LOW}], "best": LOW,
                 "stops_first": False}, True, None)
    out.append(("judge: low never would-deny", not low["would_deny"], repr(low)))
    out.append(("classify: non-string", classify(None, False) is None, ""))
    return out
