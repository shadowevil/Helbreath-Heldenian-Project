"""apply2.py WAVE [--apply]: mechanical move of one wave (several destination groups) out of game.cpp.

Mode 2 justification (d-090, HH-0353/0354/0355): a wave moves CGame functions into subsystem files and rewrites every call
site, which touches 10 to 27 files with one pattern (receiver.f(args) -> ns::f(*receiver, args), included headers, project
lines). A hand edit of that many sites cannot be proven; this script does the rewrite mechanically, writes a dry run first
(no --apply) into out/<wave>/, and proof3.py is its --verify: it reverses every change and compares to the baseline
(game.cpp/game.h snapshot base_*.cpp/.h in this folder, other files against their bak layer). Run go.py for the guarded apply.
Waves are configured in wave2cfg.py; set HB_ALLOW_PAREN=1 to allow a braceless-if receiver."""
import sys, os, json
sys.path.insert(0, r"C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project/.claude/tools/scripts/game_move")
from hbmove import *
from blocks import *
import wave2cfg

wave = sys.argv[1]
APPLY = "--apply" in sys.argv
WV = wave2cfg.WAVES[wave]
groups = WV["groups"]
SKIP_FILES = set(WV.get("skip_files", [])) | {"cmd_traffic.cpp", "db/database_set.cpp", "db/war_state.cpp", "db/world_content.cpp"}
if os.environ.get("HB_ALLOW_PAREN"):
    pass

data, methods = parse_members()
files = {}


def load(path):
    if path not in files:
        b = open(path, "rb").read()
        t, e = read_bytes_text(b)
        files[path] = [t, e, b]
    return files[path]


def new_file(path, text, eol="\n"):
    assert not os.path.exists(path), path
    files[path] = [text, eol, None]


# ---------------------------------------------------------------- registry (this wave only; earlier waves are committed)
moved = {}
for g in groups:
    for n in g.get("funcs", []):
        if g.get("member"):
            moved[real(n)] = dict(qual=g["qual"], style="member", ptr=g["member"]["ptr"], owner=g["member"]["owner"])
        else:
            moved[real(n)] = dict(qual=g["qual"], style="free")
    for n in g.get("plain", []):
        moved[n] = dict(qual=g["qual"], style="plain")
    for b in g.get("blocks", []):
        for n in b.get("plain_names", []):
            moved[n] = dict(qual=g["qual"], style="plain")

game_path = SRV + "/game.cpp"
gtext, geol = load(game_path)[:2]
glines = gtext.split("\n")

# ---------------------------------------------------------------- extract + transform
items = []  # (start, end(removal), group_index, kind, key, text)
decls = {}
flags = []
for gi, g in enumerate(groups):
    for n in g.get("funcs", []) + g.get("plain", []):
        s, d, e = fn_span(glines, n)
        body = "\n".join(glines[s:e + 1])
        ctx = Ctx(data, methods, moved)
        mem = g.get("member")
        t = transform_body(body, ctx, "member" if mem else "free", "m_game->" if mem else "game.")
        if ctx.flags:
            flags.append((n, ctx.flags))
        tl = t.split("\n")
        di = d - s
        plain = n in g.get("plain", [])
        if plain and ctx.rewrites:
            raise SystemExit("plain function %s uses game state %s" % (n, ctx.rewrites))
        tl[di] = rewrite_signature(tl[di], real(n), not plain and not mem, (mem["owner"] + "::") if mem else "")
        if not mem:
            tl[di] = re.sub(r"\)\s+const\s*$", ")", tl[di])
        items.append((s, e, gi, "func", n, "\n".join(tl)))
    for b in g.get("blocks", []):
        rs, re_, moved_lines = block_extent(glines, b)
        txt = "\n".join(moved_lines)
        for old, new in b.get("edits", []):
            assert old in txt, (b["key"], old)
            txt = txt.replace(old, new)
        items.append((rs, re_, gi, "block", b["key"], txt))

items.sort(key=lambda x: x[0])
for i in range(1, len(items)):
    assert items[i][0] > items[i - 1][1], "overlap %s %s" % (items[i - 1][4], items[i][4])

# same-qualifier unqualified calls inside each group's destination text; cross-group stay fully qualified
for idx, it in enumerate(items):
    s, e, gi, kind, key, txt = it
    q = groups[gi]["qual"]
    for m_name, info in moved.items():
        if info["qual"] == q and info["style"] != "member":
            txt = txt.replace("%s::%s(" % (q, m_name), "%s(" % m_name)
    items[idx] = (s, e, gi, kind, key, txt)

# ---------------------------------------------------------------- remove spans from game.cpp
remove = set()
for s, e, gi, kind, key, txt in items:
    for i in range(s, e + 1):
        remove.add(i)
    if e + 1 < len(glines) and glines[e + 1] == "" and (s == 0 or glines[s - 1] == "" or (s - 1) in remove):
        remove.add(e + 1)
gtext2 = "\n".join(l for i, l in enumerate(glines) if i not in remove)

# ---------------------------------------------------------------- call sites
calls_log = []
gtext3, ch = rewrite_calls(gtext2, moved, unq_recv="*this")
calls_log += [("game.cpp",) + c for c in ch]
load(game_path)[0] = gtext3

srv_files = []
for root, dirs, fs in os.walk(SRV):
    for f in fs:
        if f.endswith((".cpp", ".h")):
            p = os.path.join(root, f).replace("\\", "/")
            srv_files.append((p, p[len(SRV) + 1:]))
caller_files = []
for p, rel in srv_files:
    if rel in ("game.cpp", "game.h"):
        continue
    b = open(p, "rb").read()
    if not any(n.encode() in b for n in moved):
        continue
    t, _ = read_bytes_text(b)
    toks = lex(t)
    hit = [tt for i, (k, tt) in enumerate(toks) if k == "id" and tt in moved and toks[sig_next(toks, i)][1] == "("]
    if not hit:
        continue
    if rel in SKIP_FILES:
        print("SKIPPED off-limits caller:", rel, sorted(set(hit)))
        calls_log.append((rel, "-", 0, "-", "SKIPPED OFF-LIMITS"))
        continue
    if rel.endswith(".h"):
        print("WARNING header caller", rel, sorted(set(hit)))
        continue
    # files holding new destination of this wave are handled below as normal callers too
    ftext, feol = load(p)[:2]
    mctx = "m_game" if any(g.get("member") and g["source"] == rel for g in groups) else None
    t2, ch = rewrite_calls(ftext, moved, unq_recv=None, member_ctx_recv=mctx)
    calls_log += [(rel,) + c for c in ch]
    if t2 != ftext:
        files[p][0] = t2
        caller_files.append((p, rel))

bad = [c for c in calls_log if "UNHANDLED" in str(c) or "SKIPPED" in str(c)]
if bad:
    print("UNRESOLVED CALL SITES:")
    for c in bad:
        print("  ", c)


def add_include(path, inc):
    t = load(path)[0]
    line = ("#include %s" % inc) if inc.startswith("<") else '#include "%s"' % inc
    ls = t.split("\n")
    if line in ls:
        return False
    last = -1
    for i, l in enumerate(ls[:200]):
        if l.lstrip("\ufeff").startswith("#include"):
            last = i
        elif re.match(r"^(class |struct |namespace \w+\s*$|namespace\s*$|void |int |bool |static |extern |using namespace)", l) and last >= 0:
            break
    assert last >= 0, path
    ls.insert(last + 1, line)
    files[path][0] = "\n".join(ls)
    return True


# includes of each group header in game.cpp and callers
for g in groups:
    if g.get("new") or g["header"] not in ("login_server.h",):
        add_include(game_path, g["header"])
    for p, rel in caller_files:
        used = [real(n) for n in g.get("funcs", []) + g.get("plain", []) + [x for b in g.get("blocks", []) for x in b.get("plain_names", [])]
                if n.encode() in files[p][2]]
        if used and rel != g["source"]:
            hp_ = os.path.relpath(SRV + "/" + g["header"], os.path.dirname(p)).replace("\\", "/")
            add_include(p, hp_)

# ---------------------------------------------------------------- game.h declarations
hpath = SRV + "/game.h"
htext, heol = load(hpath)[:2]
hl = htext.split("\n")
cls_start = next(i for i, l in enumerate(hl) if l.startswith("class CGame"))
rm = set()
for g in groups:
    for n in g.get("funcs", []) + g.get("plain", []) + g.get("gh_only", []):
        rn = real(n)
        allm = [i for i in range(cls_start, len(hl)) if re.match(r"\t[\[\]\w:<>,\*&\s]+?\b" + rn + r"\(", hl[i])]
        idx = [i for i in allm if hl[i].split("//")[0].rstrip().endswith(";")]
        if "#" in n:
            idx = [allm[int(n.split("#")[1])]]
        if len(idx) != 1:
            # multi-line declaration: find the line with name( and the terminating ';'
            idx = allm
            assert len(idx) == 1, (n, idx)
            i = idx[0]
            j = i
            while not hl[j].split("//")[0].rstrip().endswith(";"):
                j += 1
            decl = " ".join(x.strip() for x in hl[i:j + 1])
        else:
            i = j = idx[0]
            decl = hl[i].strip()
        doc = []
        k = i - 1
        while hl[k].lstrip().startswith("///"):
            doc.insert(0, hl[k])
            k -= 1
        decls[n] = (doc, decl)
        for q in range(k + 1, j + 1):
            rm.add(q)
files[hpath][0] = "\n".join(l for i, l in enumerate(hl) if i not in rm)


def decl_with_game(decl, name, plain):
    if plain:
        return decl
    m = re.search(r"\b" + name + r"\(", decl)
    head, rest = decl[:m.start()], decl[m.end():]
    rest = re.sub(r"\)\s+const\s*;", ");", rest)
    if re.match(r"\s*\)", rest):
        return head + name + "(CGame& game" + rest
    return head + name + "(CGame& game, " + rest


def incl(x):
    return ("#include %s" % x) if x.startswith("<") else '#include "%s"' % x


# ---------------------------------------------------------------- destinations
new_cpp_hdrs = []
inserted = {}  # path -> list of lines inserted into existing files
for gi, g in enumerate(groups):
    q = g["qual"]
    parts = [it[5] for it in items if it[2] == gi]
    dl = []  # (doc, decl)
    for it in items:
        if it[2] != gi:
            continue
        if it[3] == "func":
            n = it[4]
            doc, d = decls[n]
            dd = d if g.get("member") else decl_with_game(d, real(n), n in g.get("plain", []))
            for old, new in g.get("decl_edits", {}).get(n, []):
                assert old in dd, (n, old)
                dd = dd.replace(old, new)
            dl.append((doc, dd))
        else:
            b = next(b for b in g["blocks"] if b["key"] == it[4])
            for doc, d in b.get("decls", []):
                dl.append((doc, d))
    src = SRV + "/" + g["source"]
    hdr = SRV + "/" + g["header"]
    nsline = "namespace " + q
    if g.get("member"):
        t, e = load(src)[:2]
        first_line = parts[0].split("\n")[0]
        t = t.rstrip("\n") + "\n" + "\n" + ("\n" + "\n").join(parts) + "\n"
        files[src][0] = t
        ins = []
        for x in g.get("includes", []):
            if add_include(src, x):
                ins.append(incl(x))
        inserted[g["source"]] = ins
        ht, he = load(hdr)[:2]
        hh = ht.rstrip("\n").split("\n")
        pi = next(i for i, l in enumerate(hh) if l.strip() == "private:")
        ind = g["member"].get("indent", "    ")
        blk = []
        for doc, d in dl:
            blk += [ind + x.strip() for x in doc]
            blk.append(ind + d)
            blk.append("")
        hh[pi:pi] = blk
        hins = []
        for x in g.get("header_forward", []):
            if x not in hh:
                fi = max(i for i, l in enumerate(hh) if re.match(r"(class|struct) \w+;$", l))
                hh.insert(fi + 1, x)
                hins.append(x)
        files[hdr][0] = "\n".join(hh) + "\n"
        inserted[g["header"]] = hins
        inserted["__member_%s" % g["source"]] = dict(first_line=first_line, block=blk, header=g["header"])
        continue
    if g.get("new"):
        inc = "\n".join(incl(x) for x in [g["header"]] + ([] if g.get("no_game") else ["game.h"]) + g.get("includes", []))
        us = "\n".join(g.get("usings", []) + ([""] + g["externs"] if g.get("externs") else []))
        cpp = inc + "\n\n" + (us + "\n\n" if us else "") + nsline + "\n{\n\n" + "\n\n".join(parts) + "\n\n} // " + nsline + "\n"
        new_file(src, cpp)
        h = ["#pragma once", ""]
        h += [incl(x) for x in g.get("header_includes", [])]
        if g.get("header_includes"):
            h.append("")
        h += ([] if g.get("no_game") else ["class CGame;"]) + g.get("header_forward", []) + ([] if g.get("no_game") and not g.get("header_forward") else [""]) + [nsline, "{", ""]
        for doc, d in dl:
            h += [x.strip() for x in doc]
            h.append(d)
            h.append("")
        h.append("} // " + nsline)
        new_file(hdr, "\n".join(h) + "\n")
    else:
        t, e = load(src)[:2]
        us_in = ("\n".join(g["usings"]) + "\n\n") if g.get("usings") else ""
        t = t.rstrip("\n") + "\n\n" + nsline + "\n{\n\n" + us_in + "\n\n".join(parts) + "\n\n} // " + nsline + "\n"
        files[src][0] = t
        ins = []
        for x in g.get("includes", []):
            if add_include(src, x):
                ins.append(incl(x))
        ls = files[src][0].split("\n")
        for x in g.get("externs", []):
            if x not in ls:
                ui = max(i for i, l in enumerate(ls[:80]) if l.startswith("using ") or l.startswith("namespace ") or l.startswith("extern "))
                ls.insert(ui + 1, x)
                ins.append(x)
        files[src][0] = "\n".join(ls)
        inserted[g["source"]] = ins
        ht, he = load(hdr)[:2]
        block = ["", nsline, "{", ""]
        for doc, d in dl:
            block += [x.strip() for x in doc]
            block.append(d)
            block.append("")
        block.append("} // " + nsline)
        hh = ht.rstrip("\n").split("\n")
        hins = []
        for x in g.get("header_includes", []):
            line = incl(x)
            if line not in hh:
                li = max(i for i, l in enumerate(hh) if l.startswith("#include"))
                hh.insert(li + 1, line)
                hins.append(line)
        if g.get("header_forward_game") and "class CGame;" not in hh:
            li = max(i for i, l in enumerate(hh) if l.startswith("#include"))
            hh[li + 1:li + 1] = ["", "class CGame;"]
            hins += ["class CGame;"]
        if not g.get("new"):
            for x in g.get("header_forward", []):
                if x not in hh:
                    fi = max(i for i, l in enumerate(hh) if re.match(r"class \w+;$", l))
                    hh.insert(fi + 1, x)
                    hins.append(x)
        inserted[g["header"]] = hins
        files[hdr][0] = "\n".join(hh) + "\n" + "\n".join(block) + "\n"

# ---------------------------------------------------------------- project files
def add_after(path, anchor, newlines):
    t, e = load(path)[:2]
    ls = t.split("\n")
    idx = [i for i, l in enumerate(ls) if l == anchor]
    assert len(idx) == 1, (path, anchor, idx)
    ls[idx[0] + 1:idx[0] + 1] = newlines
    files[path][0] = "\n".join(ls)
    return newlines[-1]


last = {"h": '    <ClInclude Include="config_reload.h" />', "c": '    <ClCompile Include="config_reload.cpp" />', "cm": "    config_reload.cpp"}
for g in groups:
    if not g.get("new"):
        continue
    for pf in ("Server.vcxproj", "Server.vcxproj.filters"):
        add_after(SRV + "/" + pf, last["h"] if pf == "Server.vcxproj" else last["h"], ['    <ClInclude Include="%s" />' % g["header"]])
        add_after(SRV + "/" + pf, last["c"], ['    <ClCompile Include="%s" />' % g["source"]])
    cm = SRV + "/CMakeLists.txt"
    add_after(cm, last["cm"], ["    " + g["source"]])
    last = {"h": '    <ClInclude Include="%s" />' % g["header"], "c": '    <ClCompile Include="%s" />' % g["source"], "cm": "    " + g["source"]}

# ---------------------------------------------------------------- write
outdir = SCR + "/out/" + wave
changed = []
for p, (t, e, orig) in files.items():
    nb = to_bytes(t, e)
    if orig is not None and nb == orig:
        continue
    changed.append((p, orig is None))
    if APPLY:
        open(p, "wb").write(nb)
    else:
        rel = p[len(REPO) + 1:]
        os.makedirs(os.path.dirname(outdir + "/" + rel), exist_ok=True)
        open(outdir + "/" + rel, "wb").write(nb)

print("flags:")
for n, f in flags:
    print("  ", n, f)
print("call log:")
for c in calls_log:
    print("  ", c)
print("changed:")
for p, isnew in changed:
    print("  ", "NEW " if isnew else "MOD ", p[len(REPO) + 1:])
if APPLY:
    json.dump(moved, open(SCR + "/registry_" + wave + ".json", "w"))
    json.dump(inserted, open(SCR + "/inserted_" + wave + ".json", "w"))
print("APPLIED" if APPLY else "dry run only")
