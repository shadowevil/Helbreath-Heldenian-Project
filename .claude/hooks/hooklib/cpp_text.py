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
