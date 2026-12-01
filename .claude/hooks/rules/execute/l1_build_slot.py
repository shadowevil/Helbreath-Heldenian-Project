"""L1: every build or compile runs through the build slot (user, 2026-11-30, d-128: "we need to limit
builds to 50% of the CPU"; "OR run builds in succession not parallel").

The rule: start a build or compile as `python .claude/tools/build_slot.py <command...>`; the slot
runs one build at a time on half of the CPU threads.

What is checkable: a Bash / PowerShell / terminal command that puts a known build program in program
position, in a segment that is not headed by build_slot.py. Build programs: the project's build scripts
(build.ps1, build_release.ps1, build_server_linux.sh, build_client_linux.sh), MSBuild, cl, cmake
--build, make, ninja, g++, gcc, clang, clang++, nmake, devenv /build. Wrappers are looked through:
&, powershell -File/-Command, cmd /c, bash -c, wsl, env, time, nohup, timeout, Start-Process.
What is not checkable: a compile done inside a script or test driver that is not itself a build
program (a Python script that calls MSBuild), python -c spawns, a program held in a variable, iex or
eval, a build started by hand or by an MCP tool, and whether the CPU limit was honoured.

classify() is pure (the live hook and the replay both call it). LOG-ONLY: nothing here blocks.
It borrows the quote-aware tokenizer of S1 (read-only); a shared hooklib module is the follow-up.
"""
import re

from rules.execute import s1_one_server_coordinator as s1

RULE_ID = "L1"
MAX_DEPTH = 5
BUILD_SCRIPTS = {"build.ps1", "build_release.ps1", "build_server_linux.sh", "build_client_linux.sh"}
COMPILERS = {"msbuild", "cl", "make", "gmake", "mingw32-make", "nmake", "ninja", "g++", "gcc", "clang",
             "clang++", "c++", "cc"}
HELP_ARGS = {"--help", "-h", "-?", "/?", "-help", "/help", "--version", "-version", "/version", "-ver", "/ver",
             "--usage"}
SLOT_NAME = "build_slot.py"
SLOT_ENV = "HB_BUILD_SLOT"
SP_VALUE_OPTS = {"-workingdirectory", "-argumentlist", "-redirectstandardoutput", "-redirectstandarderror",
                 "-redirectstandardinput", "-verb", "-windowstyle", "-credential", "-environment"}
PREFILTER = re.compile(r"build(_release|_server_linux|_client_linux)?\.(ps1|sh)|msbuild|\bcl(\.exe)?\b|cmake|make\b|"
                       r"ninja|g\+\+|\bgcc\b|clang|\bc\+\+|\bcc\b|devenv", re.I)

MESSAGE = ("L1 (d-128): builds run one at a time on half of the CPU. Start this build or compile as "
           "`python .claude/tools/build_slot.py <command...>` (it waits for its turn, so run it in the "
           "background). Found: %s.")


def _is_help(rest):
    return any(t[0].lower() in HELP_ARGS for t in rest)


def _operand(toks):
    """The tokens with the first one marked as an operand, so a quoted script path is judged, not skipped as a string."""
    return [(toks[0][0], toks[0][0])] + toks[1:] if toks else toks


def _hit(out, kind, program):
    out.append({"kind": kind, "program": s1.basename(program)[:80]})


def _program(toks, ps, depth, out):
    """Classify one segment (leading assignments already stripped). Appends findings to out."""
    if not toks or depth > MAX_DEPTH:
        return
    head, raw0 = toks[0]
    key = s1._key(head)
    base = s1.basename(head).lower()
    rest = toks[1:]
    if head == "&" or (ps and head == "."):
        if rest:
            rest = [(rest[0][0], rest[0][0])] + rest[1:]
        return _program(rest, ps, depth, out)
    if ps and raw0[:1] in "'\"":
        return
    if base == SLOT_NAME:
        return
    if base in BUILD_SCRIPTS:
        if not _is_help(rest):
            _hit(out, "build_script", head)
        return
    if key in COMPILERS:
        targets = [t[0] for t in rest if not t[0].startswith("-")]
        if key.endswith("make") and targets == ["help"]:
            return                               # `make help` lists targets and builds nothing
        if not _is_help(rest):
            _hit(out, "compiler", head)
        return
    if key == "cmake":
        if any(t[0] == "--build" for t in rest) and not _is_help(rest):
            _hit(out, "cmake_build", head)
        return
    if key == "devenv" or key == "devenv.com":
        if any(t[0].lower() in ("/build", "/rebuild") for t in rest):
            _hit(out, "compiler", head)
        return
    if key == "cmd":
        for i, t in enumerate(rest):
            if t[0].lower() in ("/c", "/k"):
                out.extend(analyze(s1._join(rest[i + 1:]), False, depth + 1))
                return
        return
    if key in ("start-process", "saps") or (key == "start" and ps):
        return _start_process(rest, depth, out)
    if key == "start":
        pos = [t for t in rest if not t[0].startswith("/")]
        if pos:                                  # start ["title"] program
            _program(pos, False, depth + 1, out)
            if not out and len(pos) > 1:
                _program(pos[1:], False, depth + 1, out)
        return
    if key in s1.PWSH:
        i = 0
        while i < len(rest):
            o = rest[i][0].lower()
            if o in ("-command", "-c", "-co", "-com", "-comm"):
                out.extend(analyze(s1._join(rest[i + 1:]), True, depth + 1))
                return
            if o in ("-file", "-f", "-fi", "-fil"):
                if i + 1 < len(rest):
                    _program(_operand(rest[i + 1:]), True, depth + 1, out)
                return
            if o in s1.PS_VALUE_OPTS:
                i += 2
                continue
            if o.startswith("-"):
                i += 1
                continue
            out.extend(analyze(s1._join(rest[i:]), True, depth + 1))
            return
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
                    out.extend(analyze(rest[i + 1][0], False, depth + 1))
                return
            if o.startswith("-") or o.startswith("+"):
                i += 1
                continue
            break
        if i < len(rest):
            _program(_operand(rest[i:]), False, depth + 1, out)
        return
    if key == "wsl":
        i = 0
        while i < len(rest):
            o = rest[i][0].lower()
            if o in s1.WSL_ADMIN:
                return
            if o in ("-e", "--exec"):
                return _program(_operand(rest[i + 1:]), False, depth + 1, out)
            if o == "--":
                out.extend(analyze(s1._join(rest[i + 1:]), False, depth + 1))
                return
            if o in s1.WSL_VALUE_OPTS:
                i += 2
                continue
            if o.startswith("-"):
                i += 1
                continue
            out.extend(analyze(s1._join(rest[i:]), False, depth + 1))
            return
        return
    if key == "timeout":
        i = 0
        while i < len(rest) and rest[i][0].startswith("-"):
            i += 2 if rest[i][0] in ("-s", "-k", "--signal", "--kill-after") else 1
        if not ps:
            return _program(rest[i + 1:], ps, depth + 1, out)
        return
    if key in s1.SIMPLE_WRAPPERS:
        i = 0
        while i < len(rest) and (rest[i][0].startswith("-") or re.match(r"^[A-Za-z_]\w*=", rest[i][0])):
            i += 1
        return _program(rest[i:], ps, depth + 1, out)
    if key in s1.PYS:
        return
    return


def _start_process(rest, depth, out):
    """Start-Process <program> [-ArgumentList ...]: judge the program, and an interpreter by its arguments."""
    target, args, i = None, "", 0
    while i < len(rest):
        v = rest[i][0]
        o = v.lower()
        if o.startswith("-") and len(o) > 1:
            name, _, inline = o.partition(":")
            if name in ("-filepath", "-file", "-path", "-literalpath", "-fi", "-fil", "-filep"):
                target = v.split(":", 1)[1] if inline else (rest[i + 1][0] if i + 1 < len(rest) else None)
                i += 1 if inline else 2
                continue
            if name in ("-argumentlist", "-args", "-a"):
                args = v.split(":", 1)[1] if inline else (rest[i + 1][0] if i + 1 < len(rest) else "")
                i += 1 if inline else 2
                continue
            i += 2 if (name in SP_VALUE_OPTS and not inline) else 1
            continue
        if target is None:
            target = v
        elif not args:
            args = v
        i += 1
    if target:
        out.extend(analyze(target + " " + args.replace(",", " "), True, depth + 1))


def analyze(cmd, ps, depth=0):
    """Findings [{kind, program}] for one command string."""
    out = []
    if depth > MAX_DEPTH or not cmd:
        return out
    for seg in s1.tokenize(cmd, ps):
        _program(s1._strip_assign(seg, ps), ps, depth, out)
    return out


def classify(cmd, ps):
    """{findings} when the command starts an unwrapped build, else None. Pure."""
    if not isinstance(cmd, str) or not PREFILTER.search(cmd):
        return None
    if SLOT_ENV in cmd:
        return None                              # already inside a slot (or the slot's own child env)
    found = analyze(cmd, ps)
    if not found:
        return None
    return {"findings": found[:6]}


def judge(cls, subagent):
    """The row fields for a classified build."""
    if not cls:
        return None
    progs = sorted({f["program"] for f in cls["findings"]})
    return {"rule": RULE_ID, "kinds": sorted({f["kind"] for f in cls["findings"]}), "programs": progs[:6],
            "n_builds": len(cls["findings"]), "subagent": bool(subagent), "would_deny": True,
            "message": MESSAGE % ", ".join(progs[:3])}


def message(row):
    return row.get("message") or ""


# ---- self-test -------------------------------------------------------------------------------

SLOT = "python .claude/tools/build_slot.py "

# (name, ps, command, expected first kind or None)
SELF_TEST = [
    # must fire
    ("ps build.ps1 via -File", True,
     r"powershell -ExecutionPolicy Bypass -File sources\build.ps1 -Target All -Config Debug -NoDeploy", "build_script"),
    ("bash powershell -File build.ps1", False,
     r"powershell -ExecutionPolicy Bypass -File sources/build.ps1 -Target Server -Config Debug", "build_script"),
    ("quoted -File path (ps)", True,
     r'powershell -ExecutionPolicy Bypass -File "C:\p\sources\build.ps1" -Target All -NoDeploy 2>&1 | Select-String error', "build_script"),
    ("quoted -File path (bash)", False,
     r'powershell -ExecutionPolicy Bypass -File "C:\p\sources\build.ps1" -Target Server', "build_script"),
    ("quoted script after bash", False, 'bash "sources/build_client_linux.sh" nodeploy', "build_script"),
    ("wsl -e quoted script", False, 'wsl -e "./sources/build_server_linux.sh"', "build_script"),
    ("make -f build.make target", False, "make -f CMakeFiles/App.dir/build.make CMakeFiles/App.dir/a.cpp.o", "compiler"),
    ("ps call operator build_release.ps1", True, r"& .\sources\build_release.ps1", "build_script"),
    ("ps positional script", True, r"powershell sources\build.ps1 -Target Game", "build_script"),
    ("pwsh -Command with a build", True, r'pwsh -Command "cd sources; .\build.ps1 -Target All"', "build_script"),
    ("direct linux script", False, "./sources/build_server_linux.sh", "build_script"),
    ("bash linux script", False, "bash sources/build_client_linux.sh --debug", "build_script"),
    ("wsl bash -lc build script", False, 'wsl bash -lc "cd /mnt/c/p && sources/build_server_linux.sh"', "build_script"),
    ("wsl -d with cmake build", False, "wsl -d Ubuntu -- cmake --build build/linux -j8", "cmake_build"),
    ("msbuild full path", True, r'& "C:\Program Files\Microsoft Visual Studio\18\MSBuild\Current\Bin\MSBuild.exe" sources\Client.sln /m',
     "compiler"),
    ("msbuild bare", False, "msbuild sources/Server.sln -p:Configuration=Debug", "compiler"),
    ("cl", True, "cl /nologo /c a.cpp", "compiler"),
    ("make", False, "make -C sources -j8", "compiler"),
    ("ninja", False, "ninja -C build", "compiler"),
    ("g++", False, "g++ -std=c++20 -c a.cpp -o a.o", "compiler"),
    ("clang++", False, "clang++ a.cpp", "compiler"),
    ("cmake --build", False, "cmake --build build --config Debug", "cmake_build"),
    ("env and time wrappers", False, "time env CXX=g++ make all", "compiler"),
    ("nohup timeout", False, "nohup timeout 600 ./sources/build_server_linux.sh &", "build_script"),
    ("cmd /c", True, r"cmd /c sources\build.ps1", "build_script"),
    ("Start-Process powershell ArgumentList", True,
     r'Start-Process powershell -ArgumentList "-File sources\build.ps1 -Target All" -Wait', "build_script"),
    ("Start-Process msbuild", True, r"Start-Process -FilePath msbuild -ArgumentList 'a.sln' -Wait", "compiler"),
    ("slot then an unwrapped build", False, SLOT + "make -j4; msbuild a.sln", "compiler"),
    ("cd then build", False, "cd sources && ./build_client_linux.sh", "build_script"),
    ("devenv /build", True, r"devenv a.sln /build Debug", "compiler"),
    ("chained after other work", True, r"git status; powershell -File sources\build.ps1", "build_script"),
    # must not fire
    ("slot wraps build.ps1", True,
     SLOT + r"powershell -ExecutionPolicy Bypass -File sources\build.ps1 -Target All -Config Debug -NoDeploy", None),
    ("slot wraps wsl", False, SLOT + 'wsl bash -lc "make -j8"', None),
    ("slot wraps msbuild path", False, SLOT + 'msbuild a.sln', None),
    ("slot via python3 launcher and abs path", False,
     r"python C:/p/.claude/tools/build_slot.py ./sources/build_server_linux.sh", None),
    ("wsl with an already-wrapped inner command", False,
     'wsl bash -lc "python .claude/tools/build_slot.py ./sources/build_server_linux.sh"', None),
    ("slot env says already inside", False, "HB_BUILD_SLOT=1 make", None),
    ("cat the build script", False, "cat sources/build.ps1", None),
    ("grep names", False, "grep -n msbuild sources/build.ps1 sources/build_release.ps1", None),
    ("git log of build script", False, "git log --oneline -- sources/build.ps1 sources/build_server_linux.sh", None),
    ("git diff build scripts", False, "git diff sources/build_release.ps1", None),
    ("rg cmake --build text", False, "rg 'cmake --build' sources", None),
    ("echo mentions make", False, "echo run make later", None),
    ("python grep tool", False, 'python .claude/tools/grep.py "msbuild" sources', None),
    ("--help build script", True, r"powershell -File sources\build.ps1 -?", None),
    ("--help make", False, "make --help", None),
    ("make help lists targets", False, "make help", None),
    ("slot wraps quoted -File path", True,
     SLOT + r'powershell -ExecutionPolicy Bypass -File "C:\p\sources\build.ps1" -Target All', None),
    ("--version cmake", False, "cmake --version", None),
    ("--version g++", False, "g++ --version", None),
    ("cmake configure only", False, "cmake -S . -B build", None),
    ("wait for a build log", False, 'until grep -q "Build succeeded" build/msbuild.log; do sleep 5; done', None),
    ("tail the build log", False, "tail -f build/make.log", None),
    ("ps read the build log", True, r"Get-Content build\msbuild.log -Wait", None),
    ("ps wait for msbuild process", True, "Wait-Process -Name msbuild", None),
    ("ps list compilers", True, "Get-Process cl,msbuild -ErrorAction SilentlyContinue", None),
    ("other build_ scripts", False, "python sources/build_tools/gen_build_id.py", None),
    ("database build", False, "python sources/database/build_databases.py", None),
    ("deploy tool", False, "python sources/build_tools/deploy.py --dry-run", None),
    ("kit builder", False, "python .claude/skills/parchment-map/build_kit.py", None),
    ("ticket prose naming the script", False, 'python .claude/tools/tickets/tickets.py comment HH-1 "run build.ps1 then make"', None),
    ("commit message prose", False, 'git commit -m "fix msbuild warning in build.ps1"', None),
    ("ls build dir", False, "ls build/ninja build/make", None),
    ("slot passes help only", False, SLOT, None),
    ("empty", False, "", None),
]


def run_self_test():
    out = []
    for name, ps, cmd, want in SELF_TEST:
        c = classify(cmd, ps)
        got = c["findings"][0]["kind"] if c else None
        ok = got == want
        out.append(("classify: " + name, ok, "" if ok else "got %r want %r" % (got, want)))
    two = classify("make; ./sources/build_server_linux.sh", False)
    out.append(("classify: counts two builds", bool(two) and len(two["findings"]) == 2, repr(two)[:150]))
    row = judge(classify("msbuild a.sln", False), False)
    out.append(("judge: row and message", bool(row) and row["would_deny"] and "build_slot.py" in row["message"]
                and row["programs"] == ["msbuild"], repr(row)[:200]))
    out.append(("classify: non-string", classify(None, False) is None, ""))
    return out
