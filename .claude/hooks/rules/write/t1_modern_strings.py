"""T1: text is std::string / std::string_view, never raw char (user, 2026-11-29, d-089 in
.claude/docs/decisions/naming-and-phase-r.md): "all raw char values should move to string views or
strings. Any C style string manipulation should move to modern string manipulation. We also want to
avoid global string values such as m_msg and any other globally used generic message holder".
Exemption: fixed `char` fields in packed wire structs (HB_PACK_BEGIN..HB_PACK_END, d-081) and
on-disk records.

Classification: (c) partly checkable. The hook looks at the ADDED text of an edit (net of the text it
replaced, per kind) to first-party C++ and reports four kinds:
  c_call      a C string function call (strcpy, strncpy, strcat, strncat, sprintf, snprintf, vsprintf,
              vsnprintf, strtok, strlen, strcmp, strncmp, stricmp, strcasecmp, strchr, strrchr, strstr,
              strdup, wsprintf and the _s/_r/underscore/std:: spellings, plus the hb_stricmp and
              hb_strnicmp wrappers);
  char_array  a new `char name[N]` local, parameter or member, or a `std::array<char, N>`;
  char_ptr    a new `char*` / `const char*` parameter, return type, local or member;
  holder      a new DECLARATION of a member or global whose name is a generic message holder
              (m_msg, m_message, m_temp, m_tmp, m_buf, m_buffer, m_scratch, m_temp_buf ... with an m_,
              g_ or s_ prefix). A use of an existing holder is not flagged.
  mem_zero    memset, ZeroMemory, SecureZeroMemory, RtlZeroMemory or bzero on ANYTHING (user, 2026-11-29:
              "Also std::snprintf - and no memsets or ZeroMemory type functions"); a struct is
              value-initialised with {} instead. Packed wire structs and shared/packet/ are NOT exempt
              from this kind; memcpy and memmove are still not flagged. snprintf and std::snprintf are
              c_call.
Comments and string literals are blanked first (hooklib/cpp_text.py); text between HB_PACK_BEGIN and
HB_PACK_END (or #pragma pack push/pop) is dropped where the markers are visible; char_array and
char_ptr are not judged under sources/dependencies/shared/packet/ (the wire struct headers).
Not flagged on purpose: strnlen (the sanctioned wire-boundary call), unsigned/signed char buffers,
char* casts (reinterpret_cast<char*>, (char*)), `const char* what()`, a single `char` value.

NOT checkable, and why:
  memcpy / memmove              the same call moves text and binary data; a hook sees no types;
  a `char*` that is a byte buffer, or a call into a C API that needs `const char*`
                                (a type question, not a syntax one);
  strncpy / snprintf into a wire field, the sanctioned "bounded copy out": looks like any other call,
                                so it is a known false positive of c_call;
  an edit inside a packed struct whose markers are outside the fragment, outside shared/packet/;
  on-disk record structs (no marker to see); an unprefixed global holder (indistinguishable from a
  local); a holder USED but not declared by the edit; writes through Bash or scripts.
The existing backlog is thousands of sites, so the rule only reads added text. A build-time tree scan
with the same counts() gives the migration number and sees whole files (replay_t1.py --tree).

classify() is pure; the live hook and the replay both call it.
"""
import re

from hooklib.cpp_text import code_only

RULE_ID = "T1"
PREFIXES = ("sources/client/", "sources/server/", "sources/dependencies/shared/",
            "sources/sfml_engine/", "sources/ccontrols/")
EXCLUDE_PREFIXES = ("sources/dependencies/shared/asio/", "sources/dependencies/shared/vendor/")
EXCLUDE_NAMES = ("json.hpp", "string_compat.h")
WIRE_DIRS = ("sources/dependencies/shared/packet/",)
EXTS = (".cpp", ".cc", ".cxx", ".c", ".h", ".hpp", ".hxx", ".inl", ".ipp")
KINDS = ("c_call", "char_array", "char_ptr", "holder", "mem_zero")
MAX_CHARS = 1000000  # an edit or original over this is not scanned; the row says too_large

_FUNCS = (r"(?:str(?:cpy|ncpy|cat|ncat|tok|len|cmp|ncmp|chr|rchr|str|dup|casecmp|ncasecmp|icmp|nicmp"
          r"|cspn|spn|pbrk)|sprintf|snprintf|vsprintf|vsnprintf|wsprintf[AW]?|hb_stricmp|hb_strnicmp)")
# A call is bare, `std::`-qualified or global `::`-qualified; `hb::strlen`, `foo::strcpy`, `a.strlen`,
# `p->strlen` are someone else's function.
_PRE = r"(?:(?<![\w.>:])|(?<=[^\w.>:]::)|(?<=\A::)|(?<=[^\w.>:]std::)|(?<=\Astd::))"
_CALL = re.compile(_PRE + r"_{0,2}(" + _FUNCS + r")(?:_s|_r)?\s*\(")

_MEMZ = re.compile(_PRE + r"(memset|ZeroMemory|SecureZeroMemory|RtlZeroMemory|bzero)\s*\(")
_PACK_MARK = re.compile(r"\bHB_PACK_BEGIN\b|\bHB_PACK_END\b|#\s*pragma\s+pack\s*\(\s*(?:push|pop)\b")
_BIN = re.compile(r"\b(?:unsigned|signed)\s+char\b")
_CASTS = re.compile(r"<\s*(?:const\s+)?(?:volatile\s+)?char\s*\*+\s*(?:const\s*)?>"
                    r"|\(\s*(?:const\s+)?char\s*\*+\s*\)")
_WHAT = re.compile(r"\bchar\s*\*\s*what\s*\(")
_ARRAY = re.compile(r"\bchar\s+[A-Za-z_]\w*\s*\[|\bstd\s*::\s*array\s*<\s*char\s*,|\barray\s*<\s*char\s*,")
_PTR = re.compile(r"\bchar\s*\*|\bchar\s+const\s*\*")

_HOLDER_NAME = (r"[mgs]_(?:msg|message|temp|tmp|scratch|buf|buffer|(?:temp|tmp|msg|message|text|str|work|line|out|scratch)"
                r"_buf(?:fer)?)\d*")
_HOLDER = re.compile(r"(?<![\w])" + _HOLDER_NAME + r"\b")
_KEYWORDS = frozenset(("return", "case", "else", "throw", "delete", "goto", "new", "and", "or", "not", "sizeof",
                       "co_return", "co_yield", "typeof", "do", "if", "while", "for"))
_LAST_IDENT = re.compile(r"([A-Za-z_]\w*)$")

MSG = ("T1: %s adds raw char text or a generic message holder (%s%s). d-089: text is std::string (owning) "
       "or std::string_view (non-owning), never char* or char[]; C string calls (strcpy, strcat, sprintf, "
       "strtok, strlen, strcmp and the like) move to std::string members, std::format, "
       "std::string_view::find/substr and std::from_chars; no member or global is a shared scratch or "
       "message holder (m_msg and the like): build the text where it is used and pass it as a value or "
       "view. Zeroing (memset, ZeroMemory, bzero) is replaced by value-initialisation with {}. Exempt: fixed "
       "char fields in packed wire structs and on-disk records (not the zeroing calls).")


def applies(rel):
    """True for a first-party C++ source or header under a covered folder (relative path)."""
    if not rel:
        return False
    r = rel.replace("\\", "/").lower()
    if not r.endswith(EXTS) or not any(r.startswith(p) for p in PREFIXES):
        return False
    if any(r.startswith(p) for p in EXCLUDE_PREFIXES):
        return False
    return r.rsplit("/", 1)[-1] not in EXCLUDE_NAMES


def _is_wire_file(rel):
    r = rel.replace("\\", "/").lower()
    return any(r.startswith(p) for p in WIRE_DIRS)


def strip_wire(code):
    """`code` without the text between HB_PACK_BEGIN and HB_PACK_END (and #pragma pack push/pop).
    A fragment that opens inside a region (first marker is an END) drops its head; one that opens a
    region and never closes it drops its tail."""
    marks = list(_PACK_MARK.finditer(code))
    if not marks:
        return code
    first = marks[0].group(0)
    inside = first.startswith("HB_PACK_END") or "pop" in first
    out = []
    pos = 0
    for m in marks:
        is_end = m.group(0).startswith("HB_PACK_END") or "pop" in m.group(0)
        if inside and is_end:
            pos = m.end()
            inside = False
        elif not inside and not is_end:
            out.append(code[pos:m.start()])
            inside = True
    if not inside:
        out.append(code[pos:])
    return "".join(out)


def _holder_decls(code):
    """Names of generic holders DECLARED in `code`: a type token before the name and a declarator end
    after it. A use (`x = m_msg;`, `return m_msg;`, `a.m_msg`, `m_msg(...)`) is not a declaration."""
    out = []
    for m in _HOLDER.finditer(code):
        tail = code[max(0, m.start() - 80):m.start()].rstrip()
        if not tail or tail.endswith(("->", ".", "::")):
            continue
        last = _LAST_IDENT.search(tail)
        if last:
            if last.group(1) in _KEYWORDS:
                continue
        elif tail[-1] not in ">&*]":
            continue
        nxt = code[m.end():m.end() + 8].lstrip()[:1]
        if nxt in (";", "=", "{", "[", ",", ")"):
            out.append(m.group(0))
    return out


def scan(text, wire_file=False):
    """{kind: [matched names]} for the code of `text`: never prose, strings or packed wire structs.
    The comments and strings are blanked once; every kind reads that one pass."""
    whole = code_only(text)
    code = strip_wire(whole)
    found = {k: [] for k in KINDS}
    found["c_call"] = [m.group(1) for m in _CALL.finditer(code)]
    if not wire_file:
        c = _WHAT.sub(" ", _CASTS.sub(" ", _BIN.sub(" ", code)))
        found["char_array"] = ["char[]" for _ in _ARRAY.finditer(c)]
        found["char_ptr"] = ["char*" for _ in _PTR.finditer(c)]
    found["holder"] = _holder_decls(code)
    found["mem_zero"] = [m.group(1) for m in _MEMZ.finditer(whole)]
    return found


def counts(text, wire_file=False):
    """{kind: n} for `text` (what the replay's --tree reports)."""
    return {k: len(v) for k, v in scan(text, wire_file).items()}


def classify(rel, pairs):
    """The hit for one write, or None. `pairs` is [(new_text, old_text)]: the text written and the
    text it replaced ('' for a new file or an unknown original). A kind fires when the new text has
    more of it than the old text (net added)."""
    if not applies(rel):
        return None
    if any(len(new) > MAX_CHARS or len(old) > MAX_CHARS for new, old in pairs):
        return {"rule": RULE_ID, "path": rel.replace("\\", "/"), "kinds": ["too_large"], "n_added": 0,
                "counts": {}, "names": []}
    wire = _is_wire_file(rel)
    total = {}
    names = set()
    for new, old in pairs:
        f_new = scan(new, wire)
        if not any(f_new.values()):
            continue  # nothing in the new text: the old text cannot make it a net addition
        n_old = counts(old, wire)
        for k in KINDS:
            extra = len(f_new[k]) - n_old[k]
            if extra > 0:
                total[k] = total.get(k, 0) + extra
                names.update(f_new[k])
    if not total:
        return None
    return {"rule": RULE_ID, "path": rel.replace("\\", "/"), "kinds": sorted(total),
            "n_added": sum(total.values()), "counts": total, "names": sorted(names)[:8]}


def message(hit):
    if hit["kinds"] == ["too_large"]:
        return ("T1: %s was not checked: the edit or its original is over %d characters. Run replay_t1.py "
                "--tree for the whole-file count." % (hit["path"], MAX_CHARS))
    return MSG % (hit["path"], ", ".join(hit["kinds"]), "; " + ", ".join(hit["names"]) if hit.get("names") else "")


C = "sources/client/game.cpp"
S = "sources/server/game.cpp"
P = "sources/dependencies/shared/packet/packet_chat.h"
# (name, rel, [(new, old)], expected subset of the hit, or None for no hit)
SELF_TEST = [
    # --- must fire: c_call
    ("strcpy fires", C, [("strcpy(buf, name);\n", "")], {"kinds": ["c_call"], "names": ["strcpy"]}),
    ("strncpy fires", C, [("strncpy(dst, src, 10);\n", "")], {"kinds": ["c_call"]}),
    ("strcat fires", C, [("strcat(a, b);\n", "")], {"kinds": ["c_call"]}),
    ("strncat fires", C, [("strncat(a, b, 3);\n", "")], {"kinds": ["c_call"]}),
    ("sprintf fires", C, [("sprintf(out, \"%d\", n);\n", "")], {"kinds": ["c_call"], "names": ["sprintf"]}),
    ("snprintf fires", C, [("std::snprintf(out, 16, \"%d\", n);\n", "")], {"kinds": ["c_call"], "names": ["snprintf"]}),
    ("vsprintf fires", C, [("vsprintf(out, fmt, ap);\n", "")], {"kinds": ["c_call"]}),
    ("strtok fires", C, [("char* t = strtok(s, \" \");\n", "")], {"kinds": ["c_call", "char_ptr"]}),
    ("strtok_s fires", C, [("t = strtok_s(s, \" \", &ctx);\n", "")], {"kinds": ["c_call"]}),
    ("strtok_r fires", C, [("t = strtok_r(s, \" \", &ctx);\n", "")], {"kinds": ["c_call"]}),
    ("strlen fires", C, [("size_t n = strlen(s);\n", "")], {"kinds": ["c_call"]}),
    ("std strlen fires", C, [("size_t n = std::strlen(s);\n", "")], {"kinds": ["c_call"]}),
    ("strcmp fires", C, [("if (strcmp(a, b) == 0) {}\n", "")], {"kinds": ["c_call"]}),
    ("strncmp fires", C, [("if (strncmp(a, b, 3) == 0) {}\n", "")], {"kinds": ["c_call"]}),
    ("stricmp fires", C, [("if (_stricmp(a, b) == 0) {}\n", "")], {"kinds": ["c_call"]}),
    ("strcasecmp fires", C, [("if (strcasecmp(a, b) == 0) {}\n", "")], {"kinds": ["c_call"]}),
    ("hb_stricmp wrapper fires", C, [("if (hb_stricmp(a, b) == 0) {}\n", "")], {"kinds": ["c_call"]}),
    ("strchr fires", C, [("const char* p = strchr(s, ',');\n", "")], {"kinds": ["c_call", "char_ptr"]}),
    ("strstr fires", C, [("if (strstr(s, \"x\")) {}\n", "")], {"kinds": ["c_call"]}),
    ("wsprintf fires", C, [("wsprintf(out, fmt, 1);\n", "")], {"kinds": ["c_call"]}),
    ("strcpy_s fires", C, [("strcpy_s(dst, 10, src);\n", "")], {"kinds": ["c_call"]}),
    ("server folder fires", S, [("strcpy(a, b);\n", "")], {"kinds": ["c_call"]}),
    ("shared folder fires", "sources/dependencies/shared/util/x.cpp", [("strcpy(a, b);\n", "")], {"kinds": ["c_call"]}),
    ("sfml_engine folder fires", "sources/sfml_engine/a.cpp", [("strcpy(a, b);\n", "")], {"kinds": ["c_call"]}),
    ("ccontrols folder fires", "sources/ccontrols/a.cpp", [("strcpy(a, b);\n", "")], {"kinds": ["c_call"]}),
    ("backslash path fires", "sources\\client\\a.cpp", [("strcpy(a, b);\n", "")], {"path": "sources/client/a.cpp"}),
    ("code after a comment fires", C, [("/* x */ strcpy(a, b); // copy\n", "")], {"kinds": ["c_call"]}),
    ("calls after a block comment close fire", C, [("/* open\n*/ strlen(a);\n", "")], {"kinds": ["c_call"]}),
    # --- must fire: char_array
    ("char local array fires", C, [("char name[32];\n", "")], {"kinds": ["char_array"]}),
    ("char member array fires", "sources/client/a.h", [("\tchar m_name[16] = {};\n", "")], {"kinds": ["char_array"]}),
    ("const char array fires", C, [("const char label[] = \"x\";\n", "")], {"kinds": ["char_array"]}),
    ("char array parameter fires", C, [("void f(char buf[64]);\n", "")], {"kinds": ["char_array"]}),
    ("std array of char fires", C, [("std::array<char, 32> tmp;\n", "")], {"kinds": ["char_array"]}),
    # --- must fire: char_ptr
    ("const char pointer parameter fires", C, [("void f(const char* s);\n", "")], {"kinds": ["char_ptr"]}),
    ("char pointer member fires", "sources/client/a.h", [("\tchar* m_text;\n", "")], {"kinds": ["char_ptr"]}),
    ("char pointer spaced fires", C, [("const char *p = nullptr;\n", "")], {"kinds": ["char_ptr"]}),
    ("char pointer return fires", C, [("const char* name() const;\n", "")], {"kinds": ["char_ptr"]}),
    ("char double pointer fires", C, [("int main(int argc, char** argv)\n", "")], {"kinds": ["char_ptr"]}),
    ("char const pointer fires", C, [("char const* p;\n", "")], {"kinds": ["char_ptr"]}),
    # --- must fire: holder
    ("m_msg member fires", "sources/client/a.h", [("\tstd::string m_msg;\n", "")], {"kinds": ["holder"], "names": ["m_msg"]}),
    ("m_temp member fires", "sources/client/a.h", [("\tint m_temp = 0;\n", "")], {"kinds": ["holder"]}),
    ("m_buffer member fires", "sources/client/a.h", [("\tstd::vector<int> m_buffer;\n", "")], {"kinds": ["holder"]}),
    ("m_message fires", "sources/client/a.h", [("\tstd::string m_message;\n", "")], {"kinds": ["holder"]}),
    ("global g_msg fires", C, [("std::string g_msg;\n", "")], {"kinds": ["holder"]}),
    ("m_temp_buf fires", "sources/client/a.h", [("\tstd::string m_temp_buf{};\n", "")], {"kinds": ["holder"]}),
    ("reference holder fires", "sources/client/a.h", [("\tstd::string& m_msg;\n", "")], {"kinds": ["holder"]}),
    ("numbered holder fires", "sources/client/a.h", [("\tstd::string m_msg2;\n", "")], {"kinds": ["holder"]}),
    ("all kinds in one edit", C, [("char b[8];\nconst char* p;\nstrcpy(b, p);\nstd::string m_msg;\n", "")],
     {"kinds": ["c_call", "char_array", "char_ptr", "holder"], "n_added": 4}),
    ("multiedit second edit fires", C, [("int a = 1;\n", "int a = 0;\n"), ("strcpy(a, b);\n", "")], {"kinds": ["c_call"]}),
    ("net added in one edit fires", C, [("strcpy(a, b);\nstrcpy(c, d);\n", "strcpy(a, b);\n")], {"kinds": ["c_call"], "n_added": 1}),
    ("char array outside a packed region fires",
     "sources/dependencies/shared/entity/x.h",
     [("HB_PACK_BEGIN\nstruct A { char n[4]; };\nHB_PACK_END\nchar b[8];\n", "")], {"kinds": ["char_array"], "n_added": 1}),
    ("tail after an open region closes still judged",
     C, [("HB_PACK_BEGIN\nstruct A { char n[4]; };\nHB_PACK_END\nstrcpy(a, b);\n", "")], {"kinds": ["c_call"]}),
    ("c_call before a packed region still fires", C,
     [("strcpy(a, b);\nHB_PACK_BEGIN\nstruct A { char n[4]; };\nHB_PACK_END\n", "")], {"kinds": ["c_call"]}),
    ("c call in wire header still fires", P, [("strcpy(a, b);\n", "")], {"kinds": ["c_call"]}),
    ("holder in wire header still fires", P, [("std::string m_msg;\n", "")], {"kinds": ["holder"]}),
    ("strncpy swap adds one net only when more", C, [("strncpy(a, b, 3);\nstrcpy(c, d);\n", "strcpy(a, b);\n")],
     {"kinds": ["c_call"], "n_added": 1}),
    # --- d-089 refinement: snprintf and zeroing functions
    ("snprintf pinned", C, [("snprintf(b, sizeof(b), \"%d\", n);\n", "")], {"kinds": ["c_call"], "names": ["snprintf"]}),
    ("std snprintf pinned", C, [("int n = std::snprintf(nullptr, 0, \"%d\", v);\n", "")], {"kinds": ["c_call"], "names": ["snprintf"]}),
    ("memset fires", C, [("memset(&a, 0, sizeof(a));\n", "")], {"kinds": ["mem_zero"], "names": ["memset"]}),
    ("std memset fires", C, [("std::memset(buf, 0, 16);\n", "")], {"kinds": ["mem_zero"]}),
    ("memset on non-text fires", C, [("memset(m_grid, 0, sizeof(m_grid));\n", "")], {"kinds": ["mem_zero"]}),
    ("ZeroMemory fires", C, [("ZeroMemory(&a, sizeof(a));\n", "")], {"kinds": ["mem_zero"]}),
    ("SecureZeroMemory fires", C, [("SecureZeroMemory(p, 8);\n", "")], {"kinds": ["mem_zero"]}),
    ("RtlZeroMemory fires", C, [("RtlZeroMemory(p, 8);\n", "")], {"kinds": ["mem_zero"]}),
    ("bzero fires", C, [("bzero(p, 8);\n", "")], {"kinds": ["mem_zero"]}),
    ("memset inside a wire struct region still fires", C,
     [("HB_PACK_BEGIN\nstruct A { char n[4]; void clear() { memset(n, 0, 4); } };\nHB_PACK_END\n", "")],
     {"kinds": ["mem_zero"]}),
    ("memset in packet dir still fires", P, [("memset(&pkt, 0, sizeof(pkt));\n", "")], {"kinds": ["mem_zero"]}),
    ("memset in pragma pack region still fires", C,
     [("#pragma pack(push, 1)\nvoid f() { ZeroMemory(&a, 4); }\n#pragma pack(pop)\n", "")], {"kinds": ["mem_zero"]}),
    ("removing memset not flagged", C, [("A a{};\n", "memset(&a, 0, sizeof(a));\n")], None),
    ("unchanged memset not flagged", C, [("memset(&a, 0, 4);\nint y = 2;\n", "memset(&a, 0, 4);\nint y = 1;\n")], None),
    ("memset comment and string not flagged", C, [("// memset(&a, 0, 4);\nlog(\"ZeroMemory(\");\n", "")], None),
    ("memcpy not flagged", C, [("memcpy(dst, src, 4);\nstd::memmove(a, b, 2);\n", "")], None),
    ("value init not flagged", C, [("Packet p{};\nstd::array<int, 4> a{};\nstd::fill(a.begin(), a.end(), 0);\n", "")], None),
    ("identifier containing memset not flagged", C, [("my_memset(a); x.memset(1); p->bzero(2);\n", "")], None),
    ("memset swap for ZeroMemory keeps the count", C, [("ZeroMemory(&a, 4);\n", "memset(&a, 0, 4);\n")], None),
    # --- F2 qualified prefixes, F1 size cap
    ("global scope call fires", C, [("x = ::strlen(s);\n", "")], {"kinds": ["c_call"]}),
    ("global scope call at start of text fires", C, [("::strcpy(a, b);\n", "")], {"kinds": ["c_call"]}),
    ("global scope memset fires", C, [("y = 1; ::memset(&a, 0, 4);\n", "")], {"kinds": ["mem_zero"]}),
    ("std prefix after a paren fires", C, [("if (std::strcmp(a, b)) {}\n", "")], {"kinds": ["c_call"]}),
    ("oversize edit logs too_large", C, [("int a;\n" * 200000, "")], {"kinds": ["too_large"], "n_added": 0}),
    ("oversize original logs too_large", C, [("int a;\n", "int a;\n" * 200000)], {"kinds": ["too_large"]}),
    ("oversize hit message formats", C, [("x", "y" * 1000001)], {"kinds": ["too_large"]}),
    ("just under the cap is scanned", C, [("strcpy(a, b);\n" + "x" * 900000, "")], {"kinds": ["c_call"]}),
    # --- must not fire
    ("hb namespace strlen not flagged", C, [("n = hb::strlen(b);\n", "")], None),
    ("foo namespace strcpy not flagged", C, [("foo::strcpy(a, b);\n", "")], None),
    ("nested namespace strcmp not flagged", C, [("hb::util::strcmp(a, b); a::std::strlen(s);\n", "")], None),
    ("namespace memset not flagged", C, [("hb::memset(a, 0, 4);\n", "")], None),
    ("wire struct char field exempt", "sources/dependencies/shared/entity/x.h",
     [("HB_PACK_BEGIN\nstruct PacketChat { char name[10]; char* p; };\nHB_PACK_END\n", "")], None),
    ("wire struct whole file via Write exempt", P,
     [("#pragma once\nHB_PACK_BEGIN\nstruct PacketChat\n{\n\tchar name[10];\n\tchar text[100];\n};\nHB_PACK_END\n", "")], None),
    ("char array in packet dir without markers exempt (Edit fragment)", P, [("\tchar text[100];\n", "")], None),
    ("char pointer in packet dir exempt", P, [("const char* p;\n", "")], None),
    ("fragment inside a region (starts with END) head dropped", C,
     [("char n[4];\n};\nHB_PACK_END\nint x;\n", "")], None),
    ("fragment that opens a region and never closes it exempt", C,
     [("int x;\nHB_PACK_BEGIN\nstruct A { char n[4]; };\n", "")], None),
    ("pragma pack region exempt", C, [("#pragma pack(push, 1)\nstruct A { char n[4]; };\n#pragma pack(pop)\n", "")], None),
    ("string_view not flagged", C, [("void f(std::string_view s) { std::string_view t = s.substr(1); }\n", "")], None),
    ("std string ops not flagged", C, [("std::string s = std::format(\"{}\", 1); s += \"x\"; s.find(',');\n", "")], None),
    ("std format not flagged", C, [("auto s = std::format(\"{} {}\", a, b);\n", "")], None),
    ("removing strcpy not flagged", C, [("std::string s = a;\n", "strcpy(buf, a);\n")], None),
    ("removing all kinds not flagged", C, [("", "char b[8];\nconst char* p;\nstrcpy(b, p);\nstd::string m_msg;\n")], None),
    ("unchanged strcpy not flagged", C, [("strcpy(a, b);\nint y = 2;\n", "strcpy(a, b);\nint y = 1;\n")], None),
    ("moved strcpy not flagged", C, [("int z;\nstrcpy(a, b);\n", "strcpy(a, b);\nint z;\n")], None),
    ("renamed call keeps the count", C, [("strncpy(a, b, 3);\n", "strcpy(a, b);\n")], None),
    ("comment mention not flagged", C, [("// was strcpy(a, b); and char buf[8]; in m_msg\n/* strlen(s) */\n", "")], None),
    ("string mention not flagged", C, [("log(\"strcpy(a, b) char* m_msg;\");\n", "")], None),
    ("raw string mention not flagged", C, [("auto s = R\"(strcpy(a, b); char x[3];)\";\n", "")], None),
    ("strnlen not flagged", C, [("std::string(field, strnlen(field, sizeof(field)));\n", "")], None),
    ("member named strlen not flagged", C, [("n = s.strlen(); p->strcpy(1);\n", "")], None),
    ("identifier containing strlen not flagged", C, [("n = my_strlen(s); m_strcmp(a);\n", "")], None),
    ("cstring include not flagged", C, [("#include <cstring>\n#include <string.h>\n", "")], None),
    ("unsigned char buffer not flagged", C, [("unsigned char buf[256];\nunsigned char* p = buf;\n", "")], None),
    ("signed char buffer not flagged", C, [("signed char b[4];\n", "")], None),
    ("uint8 buffer not flagged", C, [("uint8_t buf[256];\nstd::array<uint8_t, 4> a;\n", "")], None),
    ("reinterpret cast not flagged", C, [("auto p = reinterpret_cast<char*>(buf);\nauto q = reinterpret_cast<const char*>(buf);\n", "")], None),
    ("c style cast not flagged", C, [("auto p = (char*)buf; auto q = (const char*)buf;\n", "")], None),
    ("what override not flagged", C, [("const char* what() const noexcept override { return m.c_str(); }\n", "")], None),
    ("single char not flagged", C, [("char c = s[0];\nchar sep = ',';\nstatic_cast<char>(x);\n", "")], None),
    ("sizeof char not flagged", C, [("n = sizeof(char) * 4;\n", "")], None),
    ("char16 not flagged", C, [("char16_t b[4]; char8_t c[2];\n", "")], None),
    ("holder use not flagged", C, [("x = m_msg;\nreturn m_msg;\nm_msg += \"a\";\nfoo(a, m_msg);\nif (m_msg.empty()) {}\no.m_msg = 1;\np->m_msg = 2;\n", "")], None),
    ("holder in init list not flagged", C, [("A::A() : m_msg(\"x\"), m_temp(1) {}\n", "")], None),
    ("holder already in old text not flagged", "sources/client/a.h", [("\tstd::string m_msg;\n\tint y;\n", "\tstd::string m_msg;\n")], None),
    ("specific names not flagged", "sources/client/a.h", [("\tstd::string m_message_id;\n\tstd::string m_chat_text;\n\tint m_temperature = 0;\n\tstd::string m_buffered;\n", "")], None),
    ("local named buffer not flagged", C, [("std::string buffer;\nstd::string temp;\n", "")], None),
    ("definition file string_compat exempt", "sources/server/string_compat.h", [("#define hb_stricmp _stricmp\n_stricmp(a, b);\n", "")], None),
    ("json hpp not covered", "sources/dependencies/shared/json.hpp", [("strcpy(a, b); char x[3];\n", "")], None),
    ("asio not covered", "sources/dependencies/shared/ASIO/asio/x.hpp", [("strcpy(a, b);\n", "")], None),
    ("vendor not covered", "sources/dependencies/shared/vendor/picosha2.h", [("strcpy(a, b);\n", "")], None),
    ("sqlite not covered", "sources/dependencies/sqlite3.h", [("strcpy(a, b);\n", "")], None),
    ("SFML tree not covered", "sources/SFML/include/x.hpp", [("strcpy(a, b);\n", "")], None),
    ("build tools not covered", "sources/build_tools/x.cpp", [("strcpy(a, b);\n", "")], None),
    ("markdown not covered", "sources/client/notes.md", [("strcpy(a, b);\n", "")], None),
    ("python not covered", "sources/client/x.py", [("strcpy(a, b)\n", "")], None),
    ("backup file not covered", "sources/client/game.cpp.bak_2a6ace45", [("strcpy(a, b);\n", "")], None),
    ("scratch copy not covered", ".claude/scratch/x/sources/client/a.cpp", [("strcpy(a, b);\n", "")], None),
    ("prefix must be a whole segment", "sources/client_tools/a.cpp", [("strcpy(a, b);\n", "")], None),
    ("empty text silent", C, [("", "")], None),
    ("no pairs silent", C, [], None),
]


def run_self_test():
    """[(name, ok, detail)] for every case."""
    out = []
    for name, rel, pairs, want in SELF_TEST:
        hit = classify(rel, pairs)
        if want is None:
            ok = hit is None
        else:
            ok = hit is not None and all(hit.get(k) == v for k, v in want.items())
        if ok and hit is not None:
            message(hit)  # must format without raising
        out.append((name, ok, "" if ok else "got %r" % (hit,)))
    return out
