import re
from hbmove import lex

NESTED = r"CGame::(pending_game_entry|game_entry_ttl_ms|max_pending_game_entries)"


def make_reverse(moved, members):
    def reverse_body(text):
        toks = lex(text)
        keep = []
        buf = []
        for k, x in toks:
            if k in ("lc", "bc", "str", "chr", "raw"):
                buf.append("\x00%d\x00" % len(keep))
                keep.append(x)
            else:
                buf.append(x)
        t = "".join(buf)
        for name, info in moved.items():
            if info.get("helper"):
                continue
            q = re.escape(info["qual"])
            if info["style"] == "free":
                t = re.sub(r"(?:%s::)?\b%s\((?:game|\*m_game)(, |\))" % (q, name),
                           lambda m, name=name: name + ("(" if m.group(1) == ", " else "()"), t)
            elif info["style"] == "member":
                pass
            else:
                t = re.sub(r"(?:%s::)?\b%s\(" % (q, name), name + "(", t)
        t = re.sub(r"&game(?!\.)", "this", t)
        t = re.sub(r"\bgame\.(\w+)", lambda m: m.group(1) if m.group(1) in members else m.group(0), t)
        t = re.sub(r"\bgame\b(?!\.)", "*this", t)
        t = re.sub(r"\*m_game\b", "*this", t)
        t = re.sub(r"\bm_game->(\w+)", lambda m: m.group(1) if m.group(1) in members else m.group(0), t)
        t = re.sub(NESTED, lambda m: m.group(1), t)
        t = re.sub("\x00(\\d+)\x00", lambda m: keep[int(m.group(1))], t)
        return t
    return reverse_body
