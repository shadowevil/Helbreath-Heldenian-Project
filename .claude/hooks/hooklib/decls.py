"""Header lookups for rule modules that need the tree: which other header of a folder declares a
function. Reads files lazily and only when asked; every function fails open (None)."""
import os
import re

from hooklib.cpp_text import code_only


def _decl_pattern(name):
    return re.compile(r"^[ \t]*(?!return\b|else\b|co_return\b)(?:[\w:<>,*&~]+[ \t]+)+[*&]*" + re.escape(name)
                      + r"[ \t]*\([^;{}]*\)[^;{}=]*[;{]", re.M)


def declared_elsewhere(root, skip_names=("game.h",)):
    """A callable (simple_name, rel) -> relative path of another header in rel's folder that declares
    `simple_name` as a function, or None. `skip_names` are header basenames never consulted."""
    def lookup(simple, rel):
        try:
            folder = os.path.join(root, os.path.dirname(rel))
            pat = None
            for fn in sorted(os.listdir(folder)):
                if not fn.endswith((".h", ".hpp")) or fn.lower() in skip_names:
                    continue
                with open(os.path.join(folder, fn), encoding="utf-8", errors="replace") as fh:
                    text = fh.read()
                if simple not in text:
                    continue
                pat = pat or _decl_pattern(simple)
                if pat.search(code_only(text)):
                    return (os.path.dirname(rel) + "/" + fn).replace("\\", "/")
        except Exception:
            return None
        return None
    return lookup


def file_reader(path):
    """A callable returning the text of `path` (utf-8, replacing bad bytes), or None."""
    def read():
        try:
            with open(path, encoding="utf-8", errors="replace") as fh:
                return fh.read()
        except Exception:
            return None
    return read
