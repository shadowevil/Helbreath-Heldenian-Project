"""C1: comment style (user, 2026-11-29, d-080 in .claude/docs/decisions/naming-and-phase-r.md and
coding standards sect. 7 in .claude/docs/coding-standards/formatting.md): "Comments like these
[a `// draw_angel REMOVED - moved to Screen_OnGame` tombstone and a starred banner box with an author
tag `( Snoopy )`] Should be shortened and removed to something sensible following Microsofts easily
searchable comment with description as needed".

The rule: no starred or slashed banner blocks, no author tags, no tombstones; a description is a short
`/// <summary>` XML doc comment. The sanctioned `//=====` and `//-----` section dividers stay legal
(sect. 7), so a bar is `/{6,}` slashes only.

Checkable (this module): the ADDED text of a Write, Edit or MultiEdit to a C++ file under
sources/{client,server,dependencies/shared,sfml_engine,ccontrols}/ contains
  star_banner  a `/*****` opener, a `*****` rule or `*****/` closer, or a `**  text  **` box row;
  slash_bar    a line that starts with six or more slashes;
  tombstone    in a comment: an upper-case REMOVED or MOVED, `moved|migrated to <identifier>` (code-like:
               has `_`, `::`, a `.cpp/.h` suffix or camelCase), or `removed` followed by a dash, a colon,
               `with`, `in favour of`, or ending the comment;
  author_tag   in a comment: `@author`, `Author:`, `coded by`, a trailing `( Name )`;
  date_tag     in a comment: `Date:`, `Created:`, `Modified:` followed by a digit.
Strings are skipped for the comment kinds, and a finding already in the replaced text does not count
(an edit that carries an old banner along is not a new one). Third-party trees are not covered.

Not checkable: whether a description is "sensible" or short, whether an XML doc comment adds anything,
generic prose such as `written by` or `replaced by` (ordinary in this tree), a fragment that starts
inside a block comment (only its box rows and rules are seen), and writes through Bash or scripts.
A build-time tree scan with the same classify() is the better enforcement point (hook-rules/c1).

classify() is pure; the live hook and the replay both call it.
"""
import re
from collections import Counter

RULE_ID = "C1"
PREFIXES = ("sources/client/", "sources/server/", "sources/dependencies/shared/", "sources/sfml_engine/", "sources/ccontrols/")
EXTS = (".cpp", ".cc", ".cxx", ".c", ".h", ".hpp", ".hxx", ".inl", ".ipp")
# Third-party trees and files (path segments, lower case) that no rule here applies to.
THIRD_PARTY_SEGMENTS = frozenset(("asio", "vendor", "includes", "external", "sfml", "sqlite", "third_party"))
THIRD_PARTY_PREFIXES = ("json.", "sqlite3", "miniaudio", "picosha2", "stb_")

# Strings (kept out of the comment kinds), then comments. An unterminated /* runs to the end of the text,
# so an edit that opens a banner without closing it is still seen.
_SCAN = re.compile(r'''
 (?P<str>\b(?:u8|u|U|L)?R"(?P<rd>[^()\s\\"]{0,16})\(.*?\)(?P=rd)"|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*')
|(?P<lc>//[^\n]*)
|(?P<bc>/\*.*?(?:\*/|\Z))
''', re.S | re.X)

_STAR_OPEN = re.compile(r"/\*{10,}")
_STAR_RULE = re.compile(r"^[ \t]*\*{10,}|\*{10,}/")
_STAR_BOX = re.compile(r"^[ \t]*\*\*[ \t].*[ \t]\*\*[ \t]*$")
_SLASH_BAR = re.compile(r"^[ \t]*/{6,}")

_MOVED = re.compile(r"\b(?:moved|migrated)\s+to\s+(?=[\w:.]*(?:_|::|\.(?:cpp|h|hpp)\b|[a-z][A-Z]))[\w:.]+")
_CAPS = re.compile(r"\b(?:REMOVED|MOVED)\b")
_REMOVED = re.compile("\\bremoved\\b(?=\\s*(?:[-:\u2013\u2014]|with\\b|in favou?r\\b|\\.?\\s*$))")
_AUTHOR = re.compile(r"@author\b|\bAuthor\s*:|\b[Cc]oded by\b|\(\s+[A-Z][a-z]+\s+\)\s*\**\s*$")
_DATE = re.compile(r"\b(?:Date|Created|Modified)\s*:\s*\d")

MSG = ("C1: %s adds comment-style debris (%s). d-080 and coding standards sect. 7: no banner blocks "
       "(starred boxes, ////// bars), no author or date tags, no 'X REMOVED / moved to Y' tombstones "
       "(git keeps the history). Where a function needs a description, write a short "
       "/// <summary>...</summary> XML doc comment above it, searchable by name.")


def applies(rel):
    """True for a first-party C++ source or header under a covered folder (relative path)."""
    if not rel:
        return False
    r = rel.replace("\\", "/").lower()
    if not r.endswith(EXTS) or not any(r.startswith(p) for p in PREFIXES):
        return False
    parts = r.split("/")
    if any(seg in THIRD_PARTY_SEGMENTS for seg in parts[:-1]):
        return False
    return not parts[-1].startswith(THIRD_PARTY_PREFIXES)


def _norm(s):
    return " ".join(s.split())


def _comment_lines(text):
    """The text of every comment, one entry per line, comment markers stripped."""
    out = []
    for m in _SCAN.finditer(text):
        if m.group("lc") is not None:
            out.append(m.group("lc")[2:])
        elif m.group("bc") is not None:
            body = m.group("bc")
            for ln in body.split("\n"):
                ln = ln.strip()
                if ln.startswith("/*"):
                    ln = ln[2:]
                if ln.endswith("*/"):
                    ln = ln[:-2]
                out.append(ln.strip("* \t"))
    return out


def findings(text):
    """Counter of (kind, normalized text) for every C1 finding in `text`."""
    found = Counter()
    if not text:
        return found
    blanked = _SCAN.sub(lambda m: '""' if m.group("str") is not None else m.group(0), text)
    for ln in blanked.split("\n"):
        if _STAR_OPEN.search(ln) or _STAR_RULE.search(ln) or _STAR_BOX.match(ln):
            found[("star_banner", _norm(ln))] += 1
        elif _SLASH_BAR.match(ln):
            found[("slash_bar", _norm(ln))] += 1
    # A box row outside any complete comment (a fragment that starts inside a banner) is comment text too.
    bare = _SCAN.sub(lambda m: '""' if m.group("str") is not None else "", text)
    extra = [ln.strip("* \t") for ln in bare.split("\n") if _STAR_BOX.match(ln)]
    for c in _comment_lines(text) + extra:
        if not c.strip():
            continue
        if _CAPS.search(c) or _MOVED.search(c) or _REMOVED.search(c):
            found[("tombstone", _norm(c))] += 1
        if _AUTHOR.search(c):
            found[("author_tag", _norm(c))] += 1
        if _DATE.search(c):
            found[("date_tag", _norm(c))] += 1
    return found


def classify(rel, pairs):
    """The hit for one write, or None. `pairs` is [(new_text, old_text)]: the text written and the
    text it replaced ('' for a new file or an unknown original). Counts findings that are net new."""
    if not applies(rel):
        return None
    added = Counter()
    for new, old in pairs:
        added.update(findings(new) - findings(old))
    if not added:
        return None
    kinds = sorted({k for k, _ in added})
    samples = ["%s:%s" % (k, t[:60]) for k, t in sorted(added)][:3]
    return {"rule": RULE_ID, "path": rel.replace("\\", "/"), "n_added": sum(added.values()),
            "kinds": kinds, "samples": samples}


def message(hit):
    return MSG % (hit["path"], ", ".join(hit["kinds"]))


C = "sources/client/game.cpp"
EM = "\u2014"
EN = "\u2013"
STAR_BOX = ("/" + "*" * 40 + "\n**  int CGame::has_hero_set(short a)\t\t( Snoopy )\t\t\t**\n"
            "**  description :: check the hero set\t\t\t\t**\n" + "*" * 40 + "/\n")
# (name, rel, [(new, old)], expected subset of the hit or None)
SELF_TEST = [
    # --- must fire
    ("starred banner box fires", C, [(STAR_BOX, "")], {"kinds": ["author_tag", "star_banner"]}),
    ("starred opener alone fires", C, [("/" + "*" * 20 + "\n", "")], {"kinds": ["star_banner"]}),
    ("opener without closer fires", C, [("/" + "*" * 30 + "\n** text **\nint a;\n", "")],
     {"kinds": ["star_banner"], "n_added": 2}),
    ("closer fragment fires", C, [("**  tail text  **\n" + "*" * 30 + "/\nint f();\n", "")],
     {"kinds": ["star_banner"], "n_added": 2}),
    ("slash bar fires", C, [("//" + "/" * 20 + "\n", "")], {"kinds": ["slash_bar"]}),
    ("indented slash bar fires", C, [("\t//////////\n", "")], {"kinds": ["slash_bar"]}),
    ("the file-header bar fires", "sources/client/camera.cpp",
     [("// camera.cpp: Game camera\n//\n" + "/" * 66 + "\n\n#include \"camera.h\"\n", "")],
     {"kinds": ["slash_bar"]}),
    ("tombstone upper-case fires", C, [("// draw_angel REMOVED " + EM + " moved to Screen_OnGame\n", "")],
     {"kinds": ["tombstone"]}),
    ("tombstone MOVED fires", C, [("// init_player_characteristics MOVED to network_messages_player.cpp\n", "")],
     {"kinds": ["tombstone"]}),
    ("moved to file fires", C, [("// draw_top_msg moved to screen_on_game_draw_objects.cpp\n", "")],
     {"kinds": ["tombstone"]}),
    ("moved to type fires", C, [("// Super attack overlay moved to DialogBox_HudPanel::draw_super_attack_overlay()\n", "")],
     {"kinds": ["tombstone"]}),
    ("removed dash migrated fires", C, [("// _Draw_OnLogin removed - migrated to Screen_Login\n", "")],
     {"kinds": ["tombstone"]}),
    ("removed em dash fires", C, [("// Note: change_display_mode removed " + EM + " SFML handles OpenGL\n", "")],
     {"kinds": ["tombstone"]}),
    ("removed en dash fires", C, [("// old path removed " + EN + " see the manager\n", "")], {"kinds": ["tombstone"]}),
    ("dash then removed ends fires", C, [("\t// m_v3/m_v4 were unused sprite fields " + EM + " removed\n", "")],
     {"kinds": ["tombstone"]}),
    ("removed with fires", C, [("// Guild teleport removed with guild system\n", "")], {"kinds": ["tombstone"]}),
    ("removed ends the comment fires", C, [("// Previous cursor status tracking removed\n", "")],
     {"kinds": ["tombstone"]}),
    ("removed period ends fires", C, [("int a; // old table removed.\n", "")], {"kinds": ["tombstone"]}),
    ("tombstone in block comment fires", C, [("/* helper REMOVED */\n", "")], {"kinds": ["tombstone"]}),
    ("tombstone in header fires", "sources/server/game.h", [("// handler REMOVED\n", "")], {"kinds": ["tombstone"]}),
    ("author at tag fires", C, [("// @author someone\n", "")], {"kinds": ["author_tag"]}),
    ("author colon fires", C, [("// Author: Someone\n", "")], {"kinds": ["author_tag"]}),
    ("coded by fires", C, [("** description :: Reversed and coded by Snoopy **\n", "")],
     {"kinds": ["author_tag", "star_banner"]}),
    ("name tag in comment fires", C, [("// int CGame::foo(short a)\t( Snoopy )\n", "")],
     {"kinds": ["author_tag"]}),
    ("date tag fires", C, [("// Date: 2026-11-29\n", "")], {"kinds": ["date_tag"]}),
    ("created tag fires", C, [("// Created: 24/03/2005\n", "")], {"kinds": ["date_tag"]}),
    ("two tombstones counted", C, [("// a REMOVED\n// b REMOVED\n", "")], {"n_added": 2}),
    ("new banner beside an old one fires", C,
     [("//////////\nint a;\n//////////\n", "//////////\nint a;\n")], {"n_added": 1}),
    ("backslash path fires", "sources\\server\\game.cpp", [("// x REMOVED\n", "")],
     {"path": "sources/server/game.cpp"}),
    ("shared folder fires", "sources/dependencies/shared/net/net_messages.h", [("// x REMOVED\n", "")],
     {"kinds": ["tombstone"]}),
    ("sfml engine folder fires", "sources/sfml_engine/sfml_window.cpp", [("// x REMOVED\n", "")],
     {"kinds": ["tombstone"]}),
    ("ccontrols folder fires", "sources/ccontrols/a.cpp", [("//////////\n", "")], {"kinds": ["slash_bar"]}),
    ("code before a comment fires", C, [("int a = 1; /* x */ // draw REMOVED\n", "")], {"kinds": ["tombstone"]}),
    # --- must not fire
    ("sanctioned equals divider silent", C,
     [("//=============================================================================\n// Combat Resolution\n"
       "//=============================================================================\n", "")], None),
    ("sanctioned dash divider silent", C, [("//-----------------------------------------------------------------------------\n", "")], None),
    ("five slashes silent", C, [("///// five\n", "")], None),
    ("doc summary silent", C, [("/// <summary>Returns the hero set the character wears.</summary>\nint has_hero_set();\n", "")], None),
    ("doc summary with param silent", C, [("/// <param name=\"appr\">the appearance</param>\n", "")], None),
    ("url in comment silent", C, [("// see http://example.com/a//b for the spec\n", "")], None),
    ("short star rule silent", C, [("/* x */ int a = 2 * 3; /** doc */\n", "")], None),
    ("pointer to pointer silent", C, [("int** pp = &p;\n**pp = 5;\nint a = **pp * 2;\n", "")], None),
    ("multiplication silent", C, [("int a = b * c;\nint d = (a * b) * (c * d);\n", "")], None),
    ("password mask string silent", C, [('std::string mask = "**********";\nauto s = "//////// REMOVED";\n', "")], None),
    ("prose removed list silent", C,
     [("// an entity removed, replaced or lost with the map\n", "")], None),
    ("prose removed parenthesis silent", C,
     [("// an id it did not drive is gone (removed, replaced or out of the view)\n", "")], None),
    ("prose removed mid sentence silent", C,
     [("// items removed from the bag are returned to the pool\n", "")], None),
    ("prose removed and logs silent", C,
     [("// guild chat (1) was removed and logs as local\n", "")], None),
    ("prose removed from silent", C, [("// the entry is removed from the list when it expires\n", "")], None),
    ("prose moved to the silent", C, [("// the cursor is moved to the next tile after the drag\n", "")], None),
    ("prose moved to a number silent", C, [("// camera moved to 3 positions per frame\n", "")], None),
    ("prose moved to word silent", C, [("// the item is moved to inventory when full\n", "")], None),
    ("prose modified by silent", C, [("// Base secondary chance, modified by player rating\n", "")], None),
    ("prose written by silent", C, [("// Written by the animator only.\n// created by a Foo server\n// written by hand\n", "")], None),
    ("prose replaced by silent", C, [("// the old table is replaced by the new one on login\n", "")], None),
    ("prose removal word silent", C, [("// removal of the flag happens at logout\n", "")], None),
    ("author word in code silent", C, [("std::string author = get_author();\nint date = 5;\n", "")], None),
    ("paren upper-case status silent", C, [("// CLEROTH - CRASH BUG ( STATUS )\n", "")], None),
    ("paren with word silent", C, [("// call foo( bar ) first\nfoo( Bar ) ;\n", "")], None),
    ("string literal silent", C, [('log("item REMOVED, moved to bag_x");\n', "")], None),
    ("string literal with comment marker silent", C, [('auto s = "REMOVED // x"; int a;\n', "")], None),
    ("raw string silent", C, [('auto s = R"(\n// draw REMOVED\n//////////\n)";\n', "")], None),
    ("old banner untouched silent", C,
     [("//////////\nint y = 2;\n", "//////////\nint y = 1;\n")], None),
    ("re-indented old banner silent", C,
     [("\t\t//////////\n// x REMOVED\n", "//////////\n// x   REMOVED\n")], None),
    ("old star box untouched silent", C, [(STAR_BOX + "int y = 2;\n", STAR_BOX + "int y = 1;\n")], None),
    ("removing a banner silent", C, [("int y = 2;\n", STAR_BOX)], None),
    ("empty text silent", C, [("", "")], None),
    ("no pairs silent", C, [], None),
    ("sqlite header not covered", "sources/dependencies/shared/sqlite3.h", [("// x REMOVED\n//////////\n", "")], None),
    ("asio not covered", "sources/dependencies/shared/ASIO/asio/impl.hpp", [("//////////\n// x REMOVED\n", "")], None),
    ("vendor not covered", "sources/dependencies/shared/vendor/picosha2.h", [("//////////\n", "")], None),
    ("json.hpp not covered", "sources/dependencies/shared/json.hpp", [("/" + "*" * 20 + "\n", "")], None),
    ("miniaudio includes not covered", "sources/dependencies/client/includes/miniaudio.h", [("//////////\n", "")], None),
    ("client includes folder not covered", "sources/client/includes/x.h", [("//////////\n", "")], None),
    ("miniaudio impl not covered", "sources/client/miniaudio_impl.cpp", [("//////////\n", "")], None),
    ("dependencies client not covered", "sources/dependencies/client/foo.h", [("// x REMOVED\n", "")], None),
    ("sfml dependency not covered", "sources/dependencies/SFML/include/a.hpp", [("//////////\n", "")], None),
    ("build file not covered", "sources/client/CMakeLists.txt", [("# x REMOVED\n", "")], None),
    ("vcxproj not covered", "sources/client/Client.vcxproj", [("<!-- x REMOVED -->\n", "")], None),
    ("markdown not covered", "sources/client/notes.md", [("//////////\n", "")], None),
    ("scratch copy not covered", ".claude/scratch/x/sources/client/a.cpp", [("//////////\n", "")], None),
    ("tools folder not covered", "tools/a.cpp", [("//////////\n", "")], None),
    ("prefix must be a whole segment", "sources/client_tools/a.cpp", [("//////////\n", "")], None),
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
