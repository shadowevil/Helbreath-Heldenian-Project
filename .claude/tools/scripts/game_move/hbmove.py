"""Mechanical move helpers for HH-0353 (server game.cpp waves S10-S16)."""
import re, sys, subprocess, os, json

REPO = "C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project"
SRV = REPO + "/sources/server"
SCR = REPO + "/.claude/tools/scripts/game_move"


# ---------------------------------------------------------------- files
def git_show(rel):
    if rel in ("sources/server/game.cpp", "sources/server/game.h"):
        return open(SCR + "/base_" + rel.split("/")[-1].replace(".", ".", 1).replace("game.cpp", "game.cpp").replace("game.h", "game.h"), "rb").read()
    return subprocess.run(["git", "-C", REPO, "show", "10ded2af:" + rel], capture_output=True).stdout


def read_bytes_text(b):
    """bytes -> (text with \\n only, eol). Asserts a uniform line ending."""
    crlf = b.count(b"\r\n")
    lf = b.count(b"\n")
    if crlf == 0:
        eol = "\n"
    elif crlf == lf:
        eol = "\r\n"
    else:
        raise SystemExit("mixed line endings")
    t = b.decode("utf-8")
    if eol == "\r\n":
        t = t.replace("\r\n", "\n")
    return t, eol


def to_bytes(text, eol):
    if eol == "\r\n":
        text = text.replace("\n", "\r\n")
    return text.encode("utf-8")


def read_file(path):
    return read_bytes_text(open(path, "rb").read())


def write_file(path, text, eol):
    open(path, "wb").write(to_bytes(text, eol))


# ---------------------------------------------------------------- lexer
TOK = re.compile(
    r'''(?P<lc>//[^\n]*)|(?P<bc>/\*.*?\*/)|(?P<raw>R"(?P<d>[^()\\\s]*)\(.*?\)(?P=d)")'''
    r'''|(?P<str>(?:u8|u|U|L)?"(?:\\.|[^"\\\n])*")|(?P<chr>'(?:\\.|[^'\\\n])+')'''
    r'''|(?P<num>\d[\w']*(?:\.\w*)?)|(?P<id>[A-Za-z_]\w*)|(?P<ws>\s+)|(?P<op>->|::|.)''',
    re.S,
)


def lex(text):
    pos = 0
    toks = []
    while pos < len(text):
        m = TOK.match(text, pos)
        if not m:
            raise SystemExit("lex fail at %d: %r" % (pos, text[pos:pos + 30]))
        kind = m.lastgroup
        if kind == "d":
            kind = "raw"
        toks.append([kind, m.group(0)])
        pos = m.end()
    assert "".join(t for _, t in toks) == text
    return toks


def sig_next(toks, i):
    j = i + 1
    while j < len(toks) and toks[j][0] in ("ws", "lc", "bc"):
        j += 1
    return j


def sig_prev(toks, i):
    j = i - 1
    while j >= 0 and toks[j][0] in ("ws", "lc", "bc"):
        j -= 1
    return j


def brace_balanced(text):
    d = 0
    for k, t in lex(text):
        if k == "op":
            if t == "{":
                d += 1
            elif t == "}":
                d -= 1
                if d < 0:
                    return False
    return d == 0


# ---------------------------------------------------------------- CGame members
def parse_members():
    t, _ = read_bytes_text(git_show("sources/server/game.h"))
    i = t.index("class CGame")
    body = t[i:]
    # drop the inline template member (not a declaration list)
    data = set(re.findall(r"\b(m_[A-Za-z0-9_]+|var_[A-Za-z0-9_]+|_lclients)\b", body))
    data |= {"pending_game_entry", "game_entry_ttl_ms", "max_pending_game_entries"}
    methods = set()
    inline_skip = False
    for line in body.split("\n"):
        s = line.strip()
        if s.startswith("template <typename T>"):
            inline_skip = True
        if inline_skip:
            if s == "}":
                inline_skip = False
            continue
        if not line.startswith("\t") or line.startswith("\t\t") or s.startswith(("//", "///")):
            continue
        s = s.split("//")[0]
        for m in re.finditer(r"\b([A-Za-z_]\w*)\s*\(", s):
            nm = m.group(1)
            methods.add(nm)
    methods.add("packet_or_refuse")
    methods -= {"CGame", "if", "for", "while", "switch", "return", "sizeof"}
    methods -= {m for m in methods if m.startswith("m_")}
    return data, methods


KEYWORDS = set("""alignas alignof and asm auto bool break case catch char class const consteval constexpr const_cast continue decltype default delete do double
dynamic_cast else enum explicit export extern false float for friend goto if inline int long mutable namespace new noexcept not nullptr operator or
private protected public register reinterpret_cast return short signed sizeof static static_assert static_cast struct switch template this thread_local
throw true try typedef typeid typename union unsigned using virtual void volatile while""".split())


# ---------------------------------------------------------------- spans
def real(n):
    return n.split("#")[0]


def find_def(lines, owner, name):
    k = int(name.split("#")[1]) if "#" in name else None
    pat = re.compile(r"^[A-Za-z_][^\n(]*\b" + owner + r"::" + real(name) + r"\(")
    hits = [i for i, l in enumerate(lines) if pat.match(l)]
    if k is not None:
        return hits[k]
    if len(hits) != 1:
        raise SystemExit("function %s: %d definition hits" % (name, len(hits)))
    return hits[0]


def fn_span(lines, name, owner="CGame"):
    """(doc_start, def_line, end_line) inclusive, 0-based"""
    d = find_def(lines, owner, name)
    s = d
    while s > 0 and lines[s - 1].lstrip().startswith("///"):
        s -= 1
    e = d
    while lines[e] != "}":
        e += 1
    txt = "\n".join(lines[s:e + 1])
    assert brace_balanced(txt), name
    n_if = len(re.findall(r"^\s*#\s*if", txt, re.M))
    n_end = len(re.findall(r"^\s*#\s*endif", txt, re.M))
    assert n_if == n_end and "#else" not in txt and "#elif" not in txt, name
    return s, d, e


# ---------------------------------------------------------------- transform
class Ctx:
    def __init__(self, data, methods, moved):
        self.data = data
        self.methods = methods
        self.moved = moved  # name -> dict(ns=, style='free'|'item_manager')
        self.flags = []
        self.rewrites = {}  # ident -> count (member prefix)
        self.calls = {}  # moved call -> count
        self.this_hits = 0


def transform_body(text, ctx, style, recv):
    """Rewrite CGame member references in `text` (a function from def line on).
    style 'free': recv = 'game.'; 'member': recv = 'm_game->'."""
    toks = lex(text)
    out = []
    n = len(toks)
    pending = None  # text to insert after the next '('
    convert_arrow = False
    for i, (k, t) in enumerate(toks):
        if convert_arrow and k == "op" and t == "->":
            out.append(".")
            convert_arrow = False
            continue
        if pending is not None and k == "op" and t == "(":
            j = sig_next(toks, i)
            empty = toks[j][1] == ")"
            out.append("(" + pending + ("" if empty else ", "))
            pending = None
            continue
        if k != "id":
            out.append(t)
            continue
        p = sig_prev(toks, i)
        prev = toks[p][1] if p >= 0 else ""
        nxt = toks[sig_next(toks, i)][1] if sig_next(toks, i) < n else ""
        if prev in (".", "->", "::"):
            out.append(t)
            continue
        if t == "game" :
            ctx.flags.append("identifier 'game' already used in body")
        if t == "this":
            ctx.this_hits += 1
            # *this -> game ; this -> &game
            if prev == "*":
                # remove the preceding '*' already emitted
                for q in range(len(out) - 1, -1, -1):
                    if out[q] == "*":
                        out[q] = ""
                        break
                out.append("game" if style == "free" else "*m_game")
                ctx.flags.append("*this -> %s" % ("game" if style == "free" else "*m_game"))
            elif nxt == "->":
                out.append("game" if style == "free" else "m_game")
                convert_arrow = (style == "free")
                ctx.flags.append("this-> member access")
            else:
                out.append("&game" if style == "free" else "m_game")
                ctx.flags.append("this -> &game")
            continue
        if t in ctx.moved and nxt == "(":
            info = ctx.moved[t]
            if info["style"] == "free":
                out.append("%s::%s" % (info["qual"], t))
                pending = ("game" if style == "free" else "*m_game")
            elif info["style"] == "plain":
                out.append("%s::%s" % (info["qual"], t))
            elif info["style"] == "member":
                out.append(t)
            else:
                # member of ItemManager etc: game->m_item_manager->f
                out.append("%sm_item_manager->%s" % (recv, t))
            ctx.calls[t] = ctx.calls.get(t, 0) + 1
            continue
        if t in ("pending_game_entry", "game_entry_ttl_ms", "max_pending_game_entries"):
            out.append("CGame::" + t)
            ctx.rewrites[t] = ctx.rewrites.get(t, 0) + 1
            continue
        if t in ctx.data:
            out.append(recv + t)
            ctx.rewrites[t] = ctx.rewrites.get(t, 0) + 1
            continue
        if t in ctx.methods:
            if nxt == "(" or (nxt == "<" and t == "packet_or_refuse"):
                out.append(recv + t)
                ctx.rewrites[t] = ctx.rewrites.get(t, 0) + 1
            else:
                ctx.flags.append("method name without call: %s (prev=%r next=%r)" % (t, prev, nxt))
                out.append(t)
            continue
        out.append(t)
    return "".join(out)


def rewrite_signature(def_line, name, free, owner_prefix=""):
    """RET CGame::name(params) -> RET name(CGame& game, params) (free) or RET <owner_prefix>name(params)"""
    m = re.search(r"\bCGame::" + name + r"\(", def_line)
    assert m, def_line
    head = def_line[:m.start()]
    rest = def_line[m.end():]
    if free:
        if re.match(r"\s*\)", rest):
            return head + name + "(CGame& game" + rest
        return head + name + "(CGame& game, " + rest
    return head + owner_prefix + name + "(" + rest


# ---------------------------------------------------------------- call-site rewriting
def rewrite_calls(text, moved, unq_recv=None, member_ctx_recv=None, filename=""):
    """Rewrite calls to moved functions outside the moved bodies.
    unq_recv: expression for an unqualified call ('*this' in CGame members), else unqualified hits are only reported.
    Returns (new_text, list of (name, line, before, after))."""
    toks = lex(text)
    n = len(toks)
    changes = []
    # line number tracking
    line_at = []
    ln = 1
    for k, t in toks:
        line_at.append(ln)
        ln += t.count("\n")
    for i in range(n):
        k, t = toks[i]
        if k != "id" or t not in moved:
            continue
        j = sig_next(toks, i)
        if j >= n or toks[j][1] != "(":
            continue
        p = sig_prev(toks, i)
        prev = toks[p][1] if p >= 0 else ""
        info = moved[t]
        before = None
        if prev == "::":
            continue  # definition or already qualified
        if prev in (".", "->"):
            q = sig_prev(toks, p)
            qt = toks[q]
            if qt[0] != "id" and qt[1] != "this":
                changes.append((t, line_at[i], "?", "UNHANDLED receiver"))
                continue
            qq = sig_prev(toks, q)
            if qq >= 0 and toks[qq][1] in ((".", "->", "::", "]") if os.environ.get("HB_ALLOW_PAREN") else (".", "->", "::", ")", "]")):
                changes.append((t, line_at[i], "?", "UNHANDLED compound receiver"))
                continue
            R = qt[1]
            arrow = prev == "->"
            e = sig_next(toks, j)
            empty = toks[e][1] == ")"
            if info["style"] == "free":
                rec = ("*" + R) if arrow else R
                if R == "this":
                    rec = "*this" if arrow else "this"
                new_head = "%s::%s(%s" % (info["qual"], t, rec)
                toks[q][1] = new_head
                for x in range(q + 1, i + 1):
                    toks[x][0] = "ws"
                    toks[x][1] = ""
                toks[j][1] = "" if empty else ", "
            elif info["style"] == "plain":
                for x in range(q, i):
                    toks[x][0] = "ws"
                    toks[x][1] = ""
                toks[i][1] = "%s::%s" % (info["qual"], t)
            else:
                # member of ItemManager: receiver m_game inside ItemManager -> bare member call
                if member_ctx_recv is not None and R == member_ctx_recv and arrow:
                    for x in range(q, i):
                        toks[x][0] = "ws"
                        toks[x][1] = ""
                else:
                    toks[i][1] = info.get("ptr", "m_item_manager") + "->" + t
            changes.append((t, line_at[i], "recv " + R + prev, "ok"))
            continue
        # unqualified
        if unq_recv is None:
            changes.append((t, line_at[i], "unq", "SKIPPED unqualified (not a CGame member context)"))
            continue
        e = sig_next(toks, j)
        empty = toks[e][1] == ")"
        if info["style"] == "free":
            toks[i][1] = "%s::%s" % (info["qual"], t)
            toks[j][1] = "(" + unq_recv + ("" if empty else ", ")
        elif info["style"] == "plain":
            toks[i][1] = "%s::%s" % (info["qual"], t)
        else:
            toks[i][1] = info.get("ptr", "m_item_manager") + "->" + t
        changes.append((t, line_at[i], "unq", "ok"))
    return "".join(t for _, t in toks), changes
