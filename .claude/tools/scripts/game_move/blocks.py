"""Shared helpers: block extents inside game.cpp (helpers moved with their users)."""
import re


def dedent_one(lines):
    out = []
    for l in lines:
        if l == "":
            out.append(l)
        else:
            assert l.startswith("\t"), "cannot dedent: %r" % l
            out.append(l[1:])
    return out


def block_extent(glines, b):
    """-> (remove_start, remove_end, moved_text_lines)  (0-based inclusive)"""
    idx = [i for i, l in enumerate(glines) if l == b["first"] or (b.get("prefix") and l.startswith(b["first"]))]
    assert len(idx) == 1, (b["key"], idx)
    s = idx[0]
    kind = b.get("kind", "span")
    if kind == "wrapped":
        # the wrapper "namespace" / "{" ... "} // namespace" around the inner marker
        ws = s
        while glines[ws] != "namespace":
            ws -= 1
        assert glines[ws + 1] == "{"
        we = s
        while glines[we] != "} // namespace":
            we += 1
        inner = glines[ws + 2:we]
        while inner and inner[-1] == "":
            inner.pop()
        return ws, we, dedent_one(inner)
    e = s
    end = b["end"]
    if isinstance(end, int):
        e = s + end - 1
    else:
        while glines[e] != end:
            e += 1
    txt = glines[s:e + 1]
    rs = s - 1 if b.get("blank_before") else s
    if b.get("blank_before"):
        assert glines[s - 1] == ""
    return rs, e, (dedent_one(txt) if b.get("dedent") else txt)
