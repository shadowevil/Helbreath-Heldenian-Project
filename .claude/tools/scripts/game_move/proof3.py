"""proof3.py W1 W2 ... : prove waves are pure moves against the baseline commit (game.cpp/game.h) and bak layers (other files).
Handles free, plain and member (class method) moves, overloads (name#k), new files and existing destinations."""
import sys, os, json, difflib
sys.path.insert(0, r"C:/Users/ShadowEvil/source/Helbreath-Heldenian-Project/.claude/tools/scripts/game_move")
from hbmove import *
from blocks import *
import wave2cfg

BASE = "10ded2af"
waves = sys.argv[1:]
data, methods = parse_members()
members = data | methods

CONST_DROP_OK = {"get_command_required_level", "find_client_by_name"}  # const members that became free functions taking const CGame&
KNOWN_EDITS = {}
if os.path.exists(SCR + "/known_edits.json"):
    KNOWN_EDITS = json.load(open(SCR + "/known_edits.json"))


def base_show(rel):
    if rel in ("sources/server/game.cpp", "sources/server/game.h"):
        return read_bytes_text(open(SCR + "/base_" + rel.split("/")[-1], "rb").read())[0]
    out =subprocess.run(["git", "-C", REPO, "show", BASE + ":" + rel], capture_output=True).stdout
    return read_bytes_text(out)[0]


moved = {}
entries = []  # (entry name incl #k, real name, group)
for wv in waves:
    for g in wave2cfg.WAVES[wv]["groups"]:
        for n in g.get("funcs", []):
            if g.get("member"):
                moved[real(n)] = dict(qual=g["qual"], style="member", ptr=g["member"]["ptr"], owner=g["member"]["owner"])
            else:
                moved[real(n)] = dict(qual=g["qual"], style="free")
            entries.append((n, real(n), g))
        for n in g.get("plain", []):
            moved[n] = dict(qual=g["qual"], style="plain")
            entries.append((n, n, g))
        for b in g.get("blocks", []):
            for n in b.get("plain_names", []):
                moved[n] = dict(qual=g["qual"], style="plain", helper=True)

fails = []


def fail(m):
    fails.append(m)
    print("FAIL:", m)


def comments(t):
    return [x for k, x in lex(t) if k in ("lc", "bc")]


def find_dest_def(text, name, plain, member=None):
    lines = text.split("\n")
    rn = real(name)
    if member:
        pat = re.compile(r"^[A-Za-z_][^\n(]*\b" + member + r"::" + rn + r"\(")
    elif plain:
        pat = re.compile(r"^[A-Za-z_][^\n(]*\b" + rn + r"\(")
    else:
        pat = re.compile(r"^[A-Za-z_][^\n(]*\b" + rn + r"\((?:const )?CGame& game[,)]")
    hits = [i for i, l in enumerate(lines) if pat.match(l) and not l.startswith((" ", "\t")) and ("CGame::" not in l or member)]
    if "#" in name:
        hits = [hits[int(name.split("#")[1])]]
    if len(hits) != 1:
        raise SystemExit("dest def %s: %d hits" % (name, len(hits)))
    d = hits[0]
    s = d
    while s > 0 and lines[s - 1].lstrip().startswith("///"):
        s -= 1
    e = d
    while lines[e] != "}":
        e += 1
    return lines, s, d, e


head_g = base_show("sources/server/game.cpp")
hlines = head_g.split("\n")
dest_cache = {}


def dest_text(g):
    p = SRV + "/" + g["source"]
    if p not in dest_cache:
        dest_cache[p] = read_file(p)[0]
    return dest_cache[p]


from rev import make_reverse
reverse_body = make_reverse(moved, members)
nfun = 0
for name, rname, g in entries:
    info = moved[rname]
    plain = info["style"] == "plain"
    mem = g["member"]["owner"] if g.get("member") else None
    dlines, s, d, e = find_dest_def(dest_text(g), name, plain, mem)
    new = "\n".join(dlines[s:e + 1])
    hs, hd, he = fn_span(hlines, name)
    old = "\n".join(hlines[hs:he + 1])
    if not mem:
        ol_ = old.split("\n")
        stripped_ = re.sub(r"\)\s+const\s*$", ")", ol_[hd - hs])
        if stripped_ != ol_[hd - hs]:
            if rname in CONST_DROP_OK:
                print("   NOTE %s: const dropped (allow-listed)" % rname)
            else:
                fail("%s: const dropped from the signature" % rname)
        ol_[hd - hs] = stripped_
        old = "\n".join(ol_)
    for o_, n_ in KNOWN_EDITS.get(name, []):
        assert o_ in old, (name, o_)
        old = old.replace(o_, n_)
    nl = new.split("\n")
    di = d - s
    if mem:
        nl[di] = nl[di].replace(mem + "::" + rname + "(", "CGame::" + rname + "(", 1)
    elif plain:
        nl[di] = nl[di].replace(" " + rname + "(", " CGame::" + rname + "(", 1)
    else:
        nl[di] = re.sub(r"\b" + rname + r"\((?:const )?CGame& game(, |\))", lambda m: "CGame::" + rname + ("(" if m.group(1) == ", " else "()"), nl[di], count=1)
    rev = reverse_body("\n".join(nl))
    nfun += 1
    if rev != old:
        fail("%s: reversed body differs from HEAD" % name)
        for l in list(difflib.unified_diff(old.split("\n"), rev.split("\n"), "base", "new", lineterm="", n=0))[:20]:
            print("    ", l)
    if comments(old) != comments(new):
        fail("%s: comments differ" % name)
    na = sum(1 for c in new.encode("utf-8") if c > 127)
    print("   %-36s lines=%-4d comment_tokens=%-3d nonascii=%d" % (name, he - hs + 1, len(comments(old)), na))
print("P1/P2: %d function bodies compared (reversed == base text; comments equal without substitution)" % nfun)

# blocks
spans = []
for name, rname, g in entries:
    s, d, e = fn_span(hlines, name)
    spans.append((s, e))
for wv in waves:
    for g in wave2cfg.WAVES[wv]["groups"]:
        for b in g.get("blocks", []):
            rs, re_, mv = block_extent(hlines, b)
            txt = "\n".join(mv)
            for o, n2 in b.get("edits", []):
                txt = txt.replace(o, n2)
            dt = dest_text(g)
            na = sum(1 for c in txt.encode("utf-8") if c > 127)
            if txt not in dt:
                fail("block %s not verbatim in %s" % (b["key"], g["source"]))
            else:
                print("P1 block %s: %d lines verbatim in %s; nonascii=%d" % (b["key"], len(mv), g["source"], na))
            spans.append((rs, re_))
spans.sort()
remove = set()
for s, e in spans:
    for i in range(s, e + 1):
        remove.add(i)
    if e + 1 < len(hlines) and hlines[e + 1] == "" and (s == 0 or hlines[s - 1] == "" or (s - 1) in remove):
        remove.add(e + 1)
expect_g = [l for i, l in enumerate(hlines) if i not in remove]

cur_g = read_file(SRV + "/game.cpp")[0]
hdrs = set()
for wv in waves:
    for g in wave2cfg.WAVES[wv]["groups"]:
        hdrs.add(g["header"])
rev_g = "\n".join(l for l in cur_g.split("\n") if not (l.startswith('#include "') and l[10:-1] in hdrs and l not in head_g.split("\n")))
nc = 0
for name, info in moved.items():
    q = re.escape(info["qual"])
    if info["style"] == "member":
        rev_g, c = re.subn(r"\b%s->%s\(" % (info["ptr"], name), name + "(", rev_g)
    elif info["style"] == "free":
        rev_g, c = re.subn(r"\b%s::%s\(\*this(, |\))" % (q, name), lambda m, name=name: name + ("(" if m.group(1) == ", " else "()"), rev_g)
    else:
        rev_g, c = re.subn(r"\b%s::%s\(" % (q, name), name + "(", rev_g)
    nc += c
if rev_g != "\n".join(expect_g):
    fail("game.cpp remainder differs from base minus moved spans")
    for l in list(difflib.unified_diff(expect_g, rev_g.split("\n"), "base-minus", "cur-rev", lineterm="", n=1))[:60]:
        print("    ", l)
else:
    print("P4 game.cpp: base minus %d spans (%d lines) == current with %d call sites reversed and group-header includes removed" % (len(spans), len(remove), nc))

# game.h
hl = base_show("sources/server/game.h").split("\n")
cs = next(i for i, l in enumerate(hl) if l.startswith("class CGame"))
rm = set()
for name, rname, g in entries:
    idx = [i for i in range(cs, len(hl)) if re.match(r"\t[\[\]\w:<>,\*&\s]+?\b" + rname + r"\(", hl[i])]
    if "#" in name:
        idx = [idx[int(name.split("#")[1])]]
    assert len(idx) == 1, (name, idx)
    i = j = idx[0]
    while not hl[j].split("//")[0].rstrip().endswith(";"):
        j += 1
    k = i - 1
    while hl[k].lstrip().startswith("///"):
        k -= 1
    for q in range(k + 1, j + 1):
        rm.add(q)
exp_h = [l for i, l in enumerate(hl) if i not in rm]
cur_h = read_file(SRV + "/game.h")[0].split("\n")
if exp_h != cur_h:
    fail("game.h differs from base minus declarations")
    for l in list(difflib.unified_diff(exp_h, cur_h, "exp", "cur", lineterm="", n=0))[:20]:
        print("    ", l)
else:
    print("P6 game.h: base minus %d declaration blocks == current" % nfun)

# other files vs bak layers
bakids = json.load(open(SCR + "/bak.json"))
first_bak = {}
for wv in waves:
    for rel in bakids.get(wv, {}).get("files", []):
        first_bak.setdefault(rel, bakids[wv]["id"])
dest_groups = {}
for wv in waves:
    for g in wave2cfg.WAVES[wv]["groups"]:
        if not g.get("new"):
            for rel in (g["source"], g["header"]):
                dest_groups.setdefault(rel, g)
ins_all = {}
member_info = {}
for wv in waves:
    f = SCR + "/inserted_" + wv + ".json"
    if os.path.exists(f):
        for rel, v in json.load(open(f)).items():
            if rel.startswith("__member_"):
                member_info[rel[len("__member_"):]] = v
            else:
                ins_all.setdefault(rel, []).extend(v)


def norm_plain(txt):
    for name, info in moved.items():
        if info["style"] == "plain" and not info.get("helper"):
            txt = re.sub(r"\b\w+(?:->|\.)%s\(" % name, name + "(", txt)
    return txt


def reverse_calls(txt, own_member_src=None):
    n_calls = 0
    for name, info in moved.items():
        q = re.escape(info["qual"])
        if info["style"] == "free":
            txt, c = re.subn(r"\b%s::%s\((\*?)(\w+)(, |\))" % (q, name), lambda m, name=name: "%s%s%s(%s" % (m.group(2), "->" if m.group(1) else ".", name, "" if m.group(3) == ", " else ")"), txt)
        elif info["style"] == "member":
            txt, c = re.subn(r"\b%s->%s\(" % (info["ptr"], name), name + "(", txt)
            if own_member_src:
                txt, c2 = re.subn(r"(?<![\w.:>])%s\(" % name, "m_game->" + name + "(", txt)
                c += c2
        else:
            txt, c = re.subn(r"\b%s::%s\(" % (q, name), name + "(", txt)
        n_calls += c
    return txt, n_calls


for rel, bid in sorted(first_bak.items()):
    if rel in ("game.cpp", "game.h", "Server.vcxproj", "Server.vcxproj.filters", "CMakeLists.txt"):
        continue
    p = SRV + "/" + rel
    old = read_bytes_text(open(p + ".bak_" + bid, "rb").read())[0]
    cur = read_file(p)[0]
    ins = ins_all.get(rel, [])
    g = dest_groups.get(rel)
    if g is not None:
        if g.get("member"):
            if rel == g["source"]:
                mi = member_info[g["source"]]
                marker = "\n\n" + mi["first_line"]
                idx = cur.rindex(marker)
                pre = cur[:idx]
                post_ok = True
            else:
                bl = member_info[g["source"]]["block"]
                cl = cur.split("\n")
                k = next(i for i in range(len(cl)) if cl[i:i + len(bl)] == bl)
                del cl[k:k + len(bl)]
                pre = "\n".join(cl)
        else:
            marker = "\nnamespace %s\n{\n\n" % g["qual"]
            idx = cur.rindex(marker)
            pre = cur[:idx]
        for x in ins:
            pl = pre.split("\n")
            if x in pl:
                k_ = pl.index(x)
                if x == "class CGame;" and k_ > 0 and pl[k_ - 1] == "":
                    del pl[k_ - 1:k_ + 1]
                else:
                    pl.remove(x)
            pre = "\n".join(pl)
        nccalls = 0
        if not (g.get("member") and rel == g["header"]):
            pre, nccalls = reverse_calls(pre, own_member_src=(rel if g.get("member") and rel == g["source"] else None))
        oldset = set(old.split("\n"))
        pre = "\n".join(l for l in pre.split("\n") if not (l.startswith('#include "') and (l[10:-1] in hdrs or l[10:-1].split("/")[-1] in hdrs) and l not in oldset))
        ok = norm_plain(pre).rstrip("\n") == norm_plain(old).rstrip("\n")
        print("P5 %s: destination prefix == bak_%s (%d inserted lines removed, %d call sites reversed): %s" % (rel, bid, len(ins), nccalls, ok))
        if not ok:
            fail("%s prefix differs" % rel)
            for l in list(difflib.unified_diff(old.split("\n"), pre.split("\n"), "bak", "cur", lineterm="", n=0))[:20]:
                print("    ", l)
        continue
    rev, n_calls = reverse_calls(cur)
    oldl = old.split("\n")
    rev = "\n".join(l for l in rev.split("\n") if not (l.startswith('#include "') and (l[10:-1] in hdrs or l[10:-1].split("/")[-1] in hdrs) and l not in oldl))
    if norm_plain(rev) != norm_plain(old):
        fail("%s differs from bak layer after reversing call sites" % rel)
        for l in list(difflib.unified_diff(oldl, rev.split("\n"), "bak", "cur-rev", lineterm="", n=0))[:20]:
            print("    ", l)
    else:
        print("P5 %s: == bak_%s after reversing %d call sites and include lines" % (rel, bid, n_calls))
print("RESULT:", "FAIL (%d)" % len(fails) if fails else "all checks passed")
