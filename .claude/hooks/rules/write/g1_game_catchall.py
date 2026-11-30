"""G1: CGame and game.cpp are not a catch-all (user, 2026-11-29, d-090 in
.claude/docs/decisions/naming-and-phase-r.md; HH-0333): "It also seems like CGame class seems to be the
catch all for general functions - things need to be categorized into header files properly.
`void hb::client::journal_note_packet(...)` - this is an example of something that doesn't belong in
CGame or the game.cpp".

The rule: a function goes in the header and source of the subsystem it serves, and is never added to
CGame or game.cpp for convenience. The server's game.cpp follows the same rule.

Classification: (c) partly checkable. WHICH subsystem a function belongs to is a design question and is
NOT checkable. What a hook can see is that an edit ADDS a function to one of the four catch-all files
(sources/client/game.cpp, sources/server/game.cpp, sources/client/game.h, sources/server/game.h), net of
the text it replaced, per kind:
  new_def         the edit adds a function definition to a game.cpp: a CGame:: member, a namespace
                  function or a static helper (same qualified name in the replaced text = a body or
                  signature edit, not an addition; a def removed here and added to another file is a
                  move and is silent, because only the four files are covered);
  misplaced_def   a new non-CGame definition whose name is declared in another header of the same
                  folder (hb::client::journal_note_packet is declared in agent_journal.h but defined in
                  game.cpp): it belongs in that header's source file. Needs the headers on disk, so the
                  entry point supplies the lookup; classify() takes it as a callable;
  new_member      the edit adds a member function declaration or inline definition (one tab deep, not a
                  data member) inside `class CGame` of a game.h. A fragment's class is found by reading
                  the file after the edit and brace-matching `class CGame`; without the file the text is
                  assumed to be inside the class.
Comments and strings are blanked first (hooklib/cpp_text.py). Definitions are recognised at column 0
or one tab (anonymous-namespace helpers); constructors, destructors, operators and control keywords
are not definitions here.

NOT checkable, and why:
  whether a function "serves" a subsystem, or is genuinely the game object's own job (on_update,
                                on_render, the lifecycle): design judgement, so a legitimate addition
                                of an own-job function is a false positive, logged for the user's eye;
  a definition indented deeper (local classes, nested namespaces), macro-generated functions, lambdas;
  a RENAME of an existing function (the new name looks added);
  CGame members defined in other files (screen_on_game.cpp and the like): the declaration in game.h
                                is what G1 sees; direct additions to those files are not covered;
  data members, which are a different smell (state in the catch-all), not judged here;
  writes through Bash or scripts.
The existing catch-all is thousands of lines (replay_g1.py --tree counts it); the rule reads only added
text. A build-time tree scan (a per-file function count that may only go down, ratcheted as HH-0333
moves code out) fits better for the migration; the hook is the nudge that stops new additions.

classify() is pure given its two optional lookups; the live hook and the replay both call it.
"""
import collections
import re

from hooklib.cpp_text import code_only

RULE_ID = "G1"
CPP_FILES = ("sources/client/game.cpp", "sources/server/game.cpp")
HDR_FILES = ("sources/client/game.h", "sources/server/game.h")
CLASS_NAME = "CGame"
KINDS = ("new_def", "misplaced_def", "new_member")
MAX_CHARS = 1000000  # an edit or original over this is not scanned; the row says too_large

_KW = frozenset(("if", "for", "while", "switch", "catch", "return", "else", "sizeof", "decltype", "alignas",
                 "static_assert", "defined", "do", "case", "throw", "co_return", "new", "delete", "typeof",
                 "operator", "using", "typedef", "friend", "namespace", "class", "struct", "union", "enum"))
_HEAD_BAD = re.compile(r"\b(?:return|else|using|typedef|friend|namespace|co_return|throw|case|goto)\b")

_DEF = re.compile(
    r"^\t?(?P<head>[A-Za-z_][^\n;{}()#=]*?)(?<=[\s*&>])(?P<name>~?[A-Za-z_]\w*(?:\s*::\s*~?[A-Za-z_]\w*)*)"
    r"[ \t]*\((?P<args>[^;{}]{0,400}?)\)(?:\s|const\b|noexcept\b|override\b|final\b|&&?|->[^;{}]{0,200}?)*\{", re.M)
_DECL = re.compile(
    r"^\t(?!\t)(?P<head>[A-Za-z_][^\n;{}()#=]*?)(?<=[\s*&>])(?P<name>~?[A-Za-z_]\w*)[ \t]*\((?P<args>[^;{}]{0,400}?)\)"
    r"(?P<tail>[^;{}=()]{0,200}?)(?:=[ \t]*(?:0|default|delete)[ \t]*)?[;{]", re.M)

MSG = ("G1: %s adds a function to the catch-all (%s%s). d-090: CGame and game.cpp are not a catch-all; a "
       "function goes in the header and source of the subsystem it serves (a free function in that "
       "subsystem's namespace or a member of its own class), and game.cpp / game.h keep only the game "
       "object's own job. Move it to its subsystem's file%s.")


def kind_of(rel):
    """'cpp' or 'h' for one of the four catch-all files (relative path), else None."""
    if not rel:
        return None
    r = rel.replace("\\", "/").lower()
    return "cpp" if r in CPP_FILES else "h" if r in HDR_FILES else None


def applies(rel):
    return kind_of(rel) is not None


def _norm(name):
    return re.sub(r"\s+", "", name)


def definitions(text):
    """Counter of qualified function-definition names in the code of `text`."""
    out = collections.Counter()
    for m in _DEF.finditer(code_only(text)):
        name = _norm(m.group("name"))
        parts = name.split("::")
        simple = parts[-1]
        if simple in _KW or parts[0] in _KW or simple.lstrip("~") == CLASS_NAME or simple.startswith("~"):
            continue
        if len(parts) > 1 and parts[-2] == simple:
            continue  # constructor
        if _HEAD_BAD.search(m.group("head")):
            continue
        out[name] += 1
    return out


def member_decls(text):
    """[(name, offset)] of member function declarations / inline definitions one tab deep in `text`."""
    code = code_only(text)
    out = []
    for m in _DECL.finditer(code):
        name = m.group("name")
        if (name in _KW or name.lstrip("~") == CLASS_NAME or name.startswith(("m_", "HB_")) or name.startswith("~")
                or _HEAD_BAD.search(m.group("head"))):
            continue
        out.append((name, m.start("name")))
    return out


def class_span(text):
    """(start, end) offsets of `class CGame { ... }` in `text` (brace matched on blanked code), or None."""
    code = code_only(text)
    m = re.search(r"\bclass\s+" + CLASS_NAME + r"\b[^;{]*\{", code)
    if not m:
        return None
    depth = 0
    for i in range(m.end() - 1, len(code)):
        c = code[i]
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return m.start(), i
    return m.start(), len(code)


def classify(rel, pairs, get_file_text=None, declared_elsewhere=None):
    """The hit for one write, or None. `pairs` is [(new_text, old_text)] ('' old for a new file or an
    unknown original). `get_file_text()` returns the file's text after the edit (or None);
    `declared_elsewhere(simple_name, rel)` returns the other header that declares the function, or None."""
    kind = kind_of(rel)
    if not kind:
        return None
    if any(len(new) > MAX_CHARS or len(old) > MAX_CHARS for new, old in pairs):
        return {"rule": RULE_ID, "path": rel.replace("\\", "/"), "kinds": ["too_large"], "n_added": 0,
                "names": [], "headers": []}
    kinds = set()
    names = []
    headers = []
    if kind == "cpp":
        for new, old in pairs:
            added = definitions(new) - definitions(old)
            for q, n in added.items():
                kinds.add("new_def")
                names.append(q)
                simple = q.split("::")[-1]
                if not q.startswith(CLASS_NAME + "::") and declared_elsewhere:
                    hdr = declared_elsewhere(simple, rel)
                    if hdr:
                        kinds.add("misplaced_def")
                        headers.append(hdr)
    else:
        file_text = None
        loaded = False
        for new, old in pairs:
            cand = member_decls(new)
            if not cand:
                continue
            inside = cand
            if get_file_text:
                if not loaded:
                    loaded = True
                    try:
                        file_text = get_file_text()
                    except Exception:
                        file_text = None
                span = class_span(file_text) if file_text else None
                pos = file_text.find(new) if file_text else -1
                if span and pos >= 0:
                    inside = [(n, o) for n, o in cand if span[0] <= pos + o < span[1]]
            old_names = collections.Counter(n for n, _ in member_decls(old))
            added = collections.Counter(n for n, _ in inside) - old_names
            for n in added:
                kinds.add("new_member")
                names.append(CLASS_NAME + "::" + n)
    if not kinds:
        return None
    return {"rule": RULE_ID, "path": rel.replace("\\", "/"), "kinds": sorted(kinds), "n_added": len(names),
            "names": sorted(set(names))[:8], "headers": sorted(set(headers))[:4]}


def message(hit):
    if hit["kinds"] == ["too_large"]:
        return ("G1: %s was not checked: the edit or its original is over %d characters. Run replay_g1.py "
                "--tree for the whole-file count." % (hit["path"], MAX_CHARS))
    to = (" (it is declared in " + ", ".join(hit["headers"]) + ")") if hit.get("headers") else ""
    names = ("; " + ", ".join(hit["names"])) if hit.get("names") else ""
    return MSG % (hit["path"], ", ".join(hit["kinds"]), names, to)


CC = "sources/client/game.cpp"
SC = "sources/server/game.cpp"
CH = "sources/client/game.h"
SH = "sources/server/game.h"
BODY = "{\n\tint x = 1;\n}\n"


def _elsewhere(simple, rel):
    return "sources/client/agent_journal.h" if simple == "journal_note_packet" else None


def _always(simple, rel):
    return "sources/client/other.h"


GH_TEXT = ("struct Helper\n{\n\tint size() const;\n};\n\nclass CGame : public base\n{\npublic:\n\tvoid on_update();\n"
           "\tvoid new_member_fn(int a);\n};\n\nstruct After\n{\n\tint count() const;\n};\n")
# (name, rel, [(new, old)], expected subset of the hit or None, get_file_text, declared_elsewhere)
SELF_TEST = [
    # --- must fire
    ("client CGame member def fires", CC, [("void CGame::do_thing(int a)\n" + BODY, "")], {"kinds": ["new_def"], "names": ["CGame::do_thing"]}, None, None),
    ("server CGame member def fires", SC, [("bool CGame::bGetThing(int a, int b)\n" + BODY, "")], {"kinds": ["new_def"]}, None, None),
    ("free function fires", CC, [("static void helper(int a)\n" + BODY, "")], {"kinds": ["new_def"], "names": ["helper"]}, None, None),
    ("namespace function fires", CC, [("void hb::client::journal_note_packet(const char* t, int n)\n" + BODY, "")],
     {"kinds": ["new_def"], "names": ["hb::client::journal_note_packet"]}, None, None),
    ("pointer return fires", SC, [("CClient* CGame::find_client(int h)\n" + BODY, "")], {"kinds": ["new_def"]}, None, None),
    ("one-tab anonymous namespace helper fires", CC, [("namespace\n{\n\tint text_width(int a)\n\t{\n\t\treturn a;\n\t}\n}\n", "")],
     {"kinds": ["new_def"], "names": ["text_width"]}, None, None),
    ("const member def fires", CC, [("int CGame::count() const\n" + BODY, "")], {"kinds": ["new_def"]}, None, None),
    ("multi-line signature fires", CC, [("void CGame::draw_it(int a,\n\tint b,\n\tint c)\n" + BODY, "")], {"kinds": ["new_def"]}, None, None),
    ("template function fires", CC, [("template <typename T>\nT clamp_it(T v)\n" + BODY, "")], {"kinds": ["new_def"]}, None, None),
    ("trailing return fires", CC, [("auto CGame::get_x() const -> int\n" + BODY, "")], {"kinds": ["new_def"]}, None, None),
    ("overload of an existing name fires", CC,
     [("void CGame::f(int a)\n" + BODY + "void CGame::f(int a, int b)\n" + BODY, "void CGame::f(int a)\n" + BODY)],
     {"kinds": ["new_def"], "n_added": 1}, None, None),
    ("whole new file Write fires", CC, [("#include <x>\nvoid CGame::a()\n" + BODY + "void CGame::b()\n" + BODY, "")],
     {"kinds": ["new_def"], "n_added": 2}, None, None),
    ("def moved INTO game.cpp fires", CC, [("void CGame::moved_in()\n" + BODY, "")], {"kinds": ["new_def"]}, None, None),
    ("multiedit second edit fires", CC, [("int a = 1;\n", "int a = 0;\n"), ("void CGame::z()\n" + BODY, "")], {"kinds": ["new_def"]}, None, None),
    ("backslash path fires", "sources\\client\\game.cpp", [("void CGame::q()\n" + BODY, "")], {"path": "sources/client/game.cpp"}, None, None),
    ("misplaced def fires with its header", CC,
     [("void hb::client::journal_note_packet(const char* t, int n)\n" + BODY, "")],
     {"kinds": ["misplaced_def", "new_def"], "headers": ["sources/client/agent_journal.h"]}, None, _elsewhere),
    ("misplaced def message names the header", CC,
     [("void hb::client::journal_note_packet(const char* t, int n)\n" + BODY, "")], {"headers": ["sources/client/agent_journal.h"]}, None, _elsewhere),
    ("unqualified free def declared elsewhere is misplaced", SC, [("void send_it(int a)\n" + BODY, "")],
     {"kinds": ["misplaced_def", "new_def"]}, None, _always),
    ("client game.h new member decl fires", CH, [("\tvoid build_widget(int a);\n", "")], {"kinds": ["new_member"], "names": ["CGame::build_widget"]}, None, None),
    ("server game.h new member decl fires", SH, [("\tbool bDoThing(int h, char c);\n", "")], {"kinds": ["new_member"]}, None, None),
    ("virtual decl fires", CH, [("\tvirtual void on_extra() = 0;\n", "")], {"kinds": ["new_member"]}, None, None),
    ("static member decl fires", CH, [("\tstatic int compute(int a);\n", "")], {"kinds": ["new_member"]}, None, None),
    ("inline member def fires", CH, [("\tint get_a() const { return m_a; }\n", "")], {"kinds": ["new_member"]}, None, None),
    ("decl inside class span fires (file text)", SH, [("\tvoid new_member_fn(int a);\n", "")], {"kinds": ["new_member"]}, lambda: GH_TEXT, None),
    ("whole game.h Write with a new member fires", CH, [(GH_TEXT, GH_TEXT.replace("\tvoid new_member_fn(int a);\n", ""))],
     {"kinds": ["new_member"], "names": ["CGame::new_member_fn"]}, lambda: GH_TEXT, None),
    ("net added one decl among old fires", CH, [("\tvoid a();\n\tvoid b();\n", "\tvoid a();\n")], {"kinds": ["new_member"], "n_added": 1}, None, None),
    # --- F3 size cap; the timing guard for the bounded patterns is in run_self_test
    ("oversize edit logs too_large", CC, [("int a;\n" * 200000, "")], {"kinds": ["too_large"], "n_added": 0}, None, None),
    ("oversize original logs too_large", SH, [("x", "y" * 1000001)], {"kinds": ["too_large"]}, None, None),
    ("signature longer than the bound is a known miss", CC,
     [("void CGame::wide(" + ", ".join("int a%d" % i for i in range(80)) + ")\n" + BODY, "")], None, None, None),
    # --- must not fire: moving out, body edits, no addition
    ("def removed from game.cpp silent", CC, [("", "void CGame::old_fn()\n" + BODY)], None, None, None),
    ("def removed and replaced by a call silent", CC, [("\thb::client::journal_note_packet(a);\n", "void hb::client::journal_note_packet(int a)\n" + BODY)], None, None, None),
    ("def moved to another file: the other file is not covered", "sources/client/agent_journal.cpp",
     [("void hb::client::journal_note_packet(int a)\n" + BODY, "")], None, None, _elsewhere),
    ("def moved elsewhere in the same file silent", CC,
     [("int x;\nvoid CGame::m()\n" + BODY, "void CGame::m()\n" + BODY + "int x;\n")], None, None, None),
    ("body edit silent", CC, [("void CGame::f(int a)\n{\n\tint x = 2;\n}\n", "void CGame::f(int a)\n" + BODY)], None, None, None),
    ("signature change keeps the name silent", CC, [("void CGame::f(int a, int b)\n" + BODY, "void CGame::f(int a)\n" + BODY)], None, None, None),
    ("misplaced name already defined here silent", CC,
     [("void hb::client::journal_note_packet(const char* t, int n)\n{\n\tint y;\n}\n", "void hb::client::journal_note_packet(const char* t, int n)\n" + BODY)],
     None, None, _elsewhere),
    ("CGame member never misplaced", CC, [("void CGame::do_thing()\n" + BODY, "")], {"kinds": ["new_def"]}, None, _always),
    ("constructor def silent", CC, [("CGame::CGame(int a) : m_a(a)\n" + BODY, "")], None, None, None),
    ("destructor def silent", CC, [("CGame::~CGame()\n" + BODY, "")], None, None, None),
    ("operator def silent", CC, [("bool CGame::operator==(const CGame& o) const\n" + BODY, "")], None, None, None),
    ("calls and control flow silent", CC,
     [("\tif (x)\n\t{\n\t}\n\tfor (int i = 0; i < 3; i++)\n\t{\n\t}\n\tswitch (a)\n\t{\n\t}\n\tfoo(x)\n\t{\n\t}\n"
       "\tauto f = [](int a) {\n\t};\n\tstd::sort(v.begin(), v.end(), [](int a, int b) {\n\t});\n", "")], None, None, None),
    ("else if and while silent", CC, [("\telse if (a)\n\t{\n\t}\n\twhile (b)\n\t{\n\t}\n", "")], None, None, None),
    ("forward declaration silent", CC, [("void CGame::f(int a);\nstatic void g(int b);\n", "")], None, None, None),
    ("call statement silent", CC, [("\tm_thing.update(a);\n\tCGame::f(1);\n", "")], None, None, None),
    ("deeper indented local silent", CC, [("\t\tvoid local_fn(int a)\n\t\t{\n\t\t}\n", "")], None, None, None),
    ("comment mention silent", CC, [("// void CGame::do_thing(int a)\n{\n}\n/* void helper() { } */\n", "")], None, None, None),
    ("string mention silent", CC, [("log(\"void CGame::f(int a) {\");\n", "")], None, None, None),
    ("raw string silent", CC, [("auto s = R\"(void CGame::f(int a)\n{\n})\";\n", "")], None, None, None),
    ("empty text silent", CC, [("", "")], None, None, None),
    ("no pairs silent", CC, [], None, None, None),
    ("data member decl silent", CH, [("\tint m_x = compute(1);\n\tstd::string m_name;\n\tstd::function<void(int)> m_cb;\n", "")], None, None, None),
    ("direct init data member name silent", CH, [("\thb::thing m_obj(1, 2);\n", "")], None, None, None),
    ("member decl removed silent", CH, [("", "\tvoid old_member(int a);\n")], None, None, None),
    ("member decl moved within game.h silent", CH, [("\tint q;\n\tvoid a();\n", "\tvoid a();\n\tint q;\n")], None, None, None),
    ("member decl signature change silent", CH, [("\tvoid a(int x, int y);\n", "\tvoid a(int x);\n")], None, None, None),
    ("decl outside class span silent (file text)", SH, [("\tint count() const;\n", "")], None, lambda: GH_TEXT, None),
    ("decl in struct before class silent (file text)", SH, [("\tint size() const;\n", "")], None, lambda: GH_TEXT, None),
    ("nested struct member at two tabs silent", CH, [("\t\tvoid nested();\n", "")], None, None, None),
    ("ctor and dtor decl silent", CH, [("\texplicit CGame(int a);\n\tvirtual ~CGame();\n", "")], None, None, None),
    ("using friend typedef silent", CH, [("\tusing X = int;\n\tfriend class Foo;\n\ttypedef int Y;\n", "")], None, None, None),
    ("comment decl silent", CH, [("\t// void commented(int a);\n", "")], None, None, None),
    ("file text unreadable falls back and does not raise", CH, [("\tvoid a();\n", "")], {"kinds": ["new_member"]}, lambda: 1 / 0, None),
    ("other client file not covered", "sources/client/agent_journal.cpp", [("void CGame::x()\n" + BODY, "")], None, None, None),
    ("other server file not covered", "sources/server/game_cmd_gm.cpp", [("void CGame::x()\n" + BODY, "")], None, None, None),
    ("client screen file not covered", "sources/client/screen_on_game.cpp", [("void CGame::x()\n" + BODY, "")], None, None, None),
    ("backup file not covered", "sources/client/game.cpp.bak_171cbbd5", [("void CGame::x()\n" + BODY, "")], None, None, None),
    ("scratch copy not covered", ".claude/scratch/x/sources/client/game.cpp", [("void CGame::x()\n" + BODY, "")], None, None, None),
    ("subfolder game.cpp not covered", "sources/client/sub/game.cpp", [("void CGame::x()\n" + BODY, "")], None, None, None),
    ("markdown not covered", "sources/client/game.md", [("void CGame::x()\n" + BODY, "")], None, None, None),
]


def run_self_test():
    """[(name, ok, detail)] for every case."""
    out = []
    for name, rel, pairs, want, ftext, elsewhere in SELF_TEST:
        hit = classify(rel, pairs, ftext, elsewhere)
        if want is None:
            ok = hit is None
        else:
            ok = hit is not None and all(hit.get(k) == v for k, v in want.items())
        if ok and hit is not None:
            message(hit)  # must format without raising
        out.append((name, ok, "" if ok else "got %r" % (hit,)))
    out.extend(_timing_cases())
    return out


def _timing_cases():
    """Linear-time guards: 4,000 declaration-like lines with no body used to take seconds (F3)."""
    import time
    cases = []
    for name, rel, text in (("definitions", CC, "void foo(a, b)\n" * 4000), ("declarations", CH, "\tvoid foo(a, b)\n" * 4000)):
        t = time.perf_counter()
        hit = classify(rel, [(text, "")])
        dt = time.perf_counter() - t
        cases.append(("timing: 4000 body-less %s under 1.5 s and silent" % name, dt < 1.5 and (hit is None or name == "declarations"),
                      "%.2f s hit=%r" % (dt, hit)))
    return cases
