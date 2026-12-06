"""C++ text helpers shared by the rule modules: blank the comments and string literals out of a
fragment so a regex over code never matches prose. Stdlib only; pure; never raises on odd input."""
import re

# Strings first (so a comment marker inside one is not a comment), then comments. An unterminated
# /* runs to the end of the text, so a fragment that opens a block comment is still blanked.
_SCAN = re.compile(r'''
 (?P<str>\b(?:u8|u|U|L)?R"(?P<rd>[^()\s\\"]{0,16})\(.*?\)(?P=rd)"|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*')
|(?P<lc>//[^\n]*)
|(?P<bc>/\*.*?(?:\*/|\Z))
''', re.S | re.X)


def code_only(text):
    """`text` with every comment and string literal replaced by blanks (newlines kept)."""
    if not text:
        return ""

    def blank(m):
        return re.sub(r"[^\n]", " ", m.group(0))

    return _SCAN.sub(blank, text)


def comments_only(text):
    """`text` with everything except comments replaced by blanks (newlines kept): code and string
    literals vanish, so a tag quoted in a string is not seen."""
    if not text:
        return ""

    def keep(m):
        if m.group("lc") is not None or m.group("bc") is not None:
            return m.group(0)
        return re.sub(r"[^\n]", " ", m.group(0))

    out = []
    pos = 0
    for m in _SCAN.finditer(text):
        out.append(re.sub(r"[^\n]", " ", text[pos:m.start()]))
        out.append(keep(m))
        pos = m.end()
    out.append(re.sub(r"[^\n]", " ", text[pos:]))
    return "".join(out)
