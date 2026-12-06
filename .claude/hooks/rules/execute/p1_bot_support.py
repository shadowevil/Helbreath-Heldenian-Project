"""P1: every player-facing feature gets a blocking bot-support sub-task (user, 2026-12-06, d-175 in
.claude/docs/decisions/bot-behaviour.md: "Yes, every feature (Recommended)"; CLAUDE.md Workflow tickets bullet).

The rule: a ticket for a new player-facing feature or mechanic has a sub-task for bot support (messages,
task, planner score, bots.json tunables) that blocks it; the feature is not done until bots can use it. New
content that bots read from world data (monsters, items, prices, maps) needs no sub-task unless it adds a
mechanic.

Classification: (c) partly checkable. The hook reads a ticket-CLI call (`tickets.py` or `author.py`, run
through python, a wrapper shell, or directly) and reports two kinds:
  file   `new` of a ticket tagged `feature` and `server` or `shared` whose summary does not mention bots,
         which names no `--blocked-by` ticket that mentions bots, and whose body carries no exemption.
         A reminder at filing time: the sub-task is normally filed after, so this fires once per feature.
  close  `set <id> --status in_review|user_review|verified|done` on a stored ticket tagged `feature` and
         `server` or `shared` (the call's own --add-tag/--remove-tag/--tags applied) that is not itself a bot
         ticket and has no blocking ticket (links.blocked_by plus the call's --blocked-by) that mentions bots.
A ticket "mentions bots" when its summary or body has the word bot or bots (`\\bbots?\\b`). Exemption: the
ticket's body (or the new call's --body-file / --from-json body) says `no bot support`, `bot support: not
needed|none|n/a|exempt`, `d-175: exempt|n/a|no bot` or `world data only`. The tag names come from
.claude/tickets/tags.json; the stored ticket is read from .claude/tickets/<id>.json at the call (the state
BEFORE the call runs, which is what a PreToolUse hook can see).

Area tags (AREA_TAGS, one line): `server` and `shared` by default. Bots are a separate server-side program
that speaks the wire protocol (d-147), not a client, so a client-only feature (a dialog, a font, a render
pass) gives them nothing to learn; replay showed `feature`+`client` is overwhelmingly UI and tooling work
(see hook-rules/p1-bot-support.md for the numbers). Add "client" to the tuple to widen it.

NOT checkable, and why: whether a feature is player-facing (the tag `feature` is the only signal; data-only
content is told apart only by the exemption phrase); whether the bot ticket really covers bots (a ticket that
says "bot" but does nothing for the feature passes); a ticket whose area is only `owner_area` with no
client/server tag; a feature that gains the tag later (`set --add-tag feature` with no status change is not
looked at); tickets written by hand-editing JSON or an MCP tool; a body held in a variable or stdin. A better
home for the check is a `tickets.py validate` rule (a ticket tagged feature+server|shared in a closing status
must have a blocked_by ticket that mentions bots, with an opt-out phrase), which sees every writer. The
ticket system belongs to its maintainer: this is proposed, not edited.

classify() is pure given read_file (the live hook and the replay both call it). LOG-ONLY: nothing blocks.
It borrows the quote-aware tokenizer of S1 (read-only).
"""
import json
import re

from hooklib import paths
from rules.execute import s1_one_server_coordinator as s1

RULE_ID = "P1"
MAX_DEPTH = 3
SCRIPTS = {"tickets.py", "author.py"}
AREA_TAGS = ("server", "shared")
FEATURE_TAG = "feature"
CLOSE_STATES = {"in_review", "user_review", "verified", "done"}
BOT_RE = re.compile(r"\bbots?\b", re.I)
EXEMPT_RE = re.compile(
    r"no\s+bot[- ]support|bot[- ]support\s*[:=-]?\s*(?:is\s+)?(?:not\s+(?:needed|required|applicable)|none|n/?a|exempt)"
    r"|d-175\s*[:=(-]?\s*(?:exempt|n/?a|not\s+applicable|no\s+bot)|world[- ]data\s+only", re.I)
ID_RE = re.compile(r"^(?:[A-Za-z][A-Za-z0-9]*-)?(\d{1,6})$")
PREFILTER = re.compile(r"(tickets|author)\.py", re.I)
VALUE_OPTS = {"--summary", "--severity", "--owner", "--author", "--status", "--target", "--tags", "--add-tag",
              "--remove-tag", "--body-file", "--append-body-file", "--body", "--link-ticket", "--link-file",
              "--link-commit", "--block", "--blocked-by", "--relates", "--remove-block", "--remove-blocked-by",
              "--remove-relates", "--from-json", "--owner-area", "--target-patch", "--link-tickets"}
MAX_READ = 200000

MESSAGE = ("P1 (d-175): %s. Every player-facing feature gets a blocking bot-support sub-task (messages, task, "
           "planner score, bots.json tunables); the feature is not done until bots can use it. File it with "
           "`--block %s` (or `set %s --blocked-by <bot ticket>`). World data that adds no mechanic is exempt: "
           "say `no bot support (world data only)` in the body. (Log-only.)")


def _tag_map(read_file, root):
    """{id: name} and {name: id} from .claude/tickets/tags.json, or empty maps."""
    txt = read_file(root + "/.claude/tickets/tags.json")
    by_id, by_name = {}, {}
    try:
        for k, v in (json.loads(txt).get("tags") or {}).items():
            by_id[str(k)] = str(v.get("name", "")).lower()
            by_name[str(v.get("name", "")).lower()] = str(k)
    except Exception:
        pass
    return by_id, by_name


def _names(values, by_id):
    """Tag names for a list of ids or names."""
    out = set()
    for v in values:
        s = str(v).strip().lower()
        if s:
            out.add(by_id.get(s, s))
    return out


def _split(value):
    return [x.strip() for x in re.split(r"[,\s]+", value or "") if x.strip()]


def _tid(raw):
    """Canonical ticket id for a bare number or `HH-12`, or None. The prefix comes from the text or HH-."""
    m = ID_RE.match(raw.strip())
    if not m:
        return None
    prefix = raw.strip().rsplit("-", 1)[0] + "-" if "-" in raw else "HH-"
    return "%s%04d" % (prefix.upper(), int(m.group(1)))


def _load(read_file, root, tid):
    txt = read_file("%s/.claude/tickets/%s.json" % (root, tid))
    try:
        t = json.loads(txt)
        return t if isinstance(t, dict) else None
    except Exception:
        return None


def mentions_bots(t):
    return bool(t) and bool(BOT_RE.search("%s\n%s" % (t.get("summary", ""), (t.get("body") or "")[:4000])))


def _exempt(text):
    return bool(text) and bool(EXEMPT_RE.search(text))


def _parse(rest):
    """Options of a `new` or `set` call -> dict of lists. rest is [(value, raw)] after the subcommand."""
    o = {"id": None, "tags": None, "add_tag": [], "remove_tag": [], "summary": "", "body_file": None,
         "blocked_by": [], "block": [], "status": None, "from_json": None, "body": None}
    i = 0
    while i < len(rest):
        v = rest[i][0]
        if v.startswith("--"):
            name, eq, inline = v.partition("=")
            name = name.lower()
            val = inline if eq else (rest[i + 1][0] if name in VALUE_OPTS and i + 1 < len(rest) else "")
            i += 1 if eq or name not in VALUE_OPTS else 2
            if name == "--tags":
                o["tags"] = _split(val)
            elif name == "--add-tag":
                o["add_tag"] += _split(val)
            elif name == "--remove-tag":
                o["remove_tag"] += _split(val)
            elif name == "--summary":
                o["summary"] = val
            elif name == "--body-file":
                o["body_file"] = val
            elif name == "--body":
                o["body"] = val
            elif name == "--blocked-by":
                o["blocked_by"] += _split(val)
            elif name == "--block":
                o["block"] += _split(val)
            elif name == "--status":
                o["status"] = val.lower()
            elif name == "--from-json":
                o["from_json"] = val
            continue
        if o["id"] is None and ID_RE.match(v):
            o["id"] = v
        i += 1
    return o


def _abs(path, cwd, root):
    p = path.replace("\\", "/")
    if re.match(r"^([A-Za-z]:|/)", p):
        return paths.normalize(p)
    return paths.normalize((cwd or root).rstrip("/") + "/" + p)


def _bot_ticket_ids(ids, read_file, root):
    for raw in ids:
        tid = _tid(raw)
        if tid and mentions_bots(_load(read_file, root, tid)):
            return True
    return False


def _judge_new(o, read_file, root, cwd):
    summary, body, tags, blocked = o["summary"], o["body"] or "", o["tags"], list(o["blocked_by"])
    if o["from_json"] and o["from_json"] != "-":
        txt = read_file(_abs(o["from_json"], cwd, root))
        try:
            rec = json.loads(txt)
        except Exception:
            return None
        summary = summary or str(rec.get("summary", ""))
        body = body or str(rec.get("body", ""))
        tags = tags if tags is not None else [str(x) for x in (rec.get("tags") or [])]
        links = rec.get("links") or {}
        blocked += [str(x) for x in (links.get("blocked_by") or [])]
    if o["body_file"] and o["body_file"] != "-":
        body = body or (read_file(_abs(o["body_file"], cwd, root)) or "")
    by_id, _ = _tag_map(read_file, root)
    names = _names(tags or [], by_id)
    if FEATURE_TAG not in names or not any(a in names for a in AREA_TAGS):
        return None
    if BOT_RE.search(summary) or _exempt(body) or _bot_ticket_ids(blocked, read_file, root):
        return None
    return {"kind": "file", "ticket": "", "summary": summary[:120], "tags": sorted(names)}


def _judge_set(o, read_file, root):
    if o["status"] not in CLOSE_STATES or not o["id"]:
        return None
    tid = _tid(o["id"])
    t = _load(read_file, root, tid) if tid else None
    if not t:
        return None
    by_id, _ = _tag_map(read_file, root)
    names = _names(t.get("tags") or [], by_id)
    if o["tags"] is not None:
        names = _names(o["tags"], by_id)
    names |= _names(o["add_tag"], by_id)
    names -= _names(o["remove_tag"], by_id)
    if FEATURE_TAG not in names or not any(a in names for a in AREA_TAGS):
        return None
    if mentions_bots({"summary": t.get("summary", ""), "body": ""}) or _exempt(t.get("body") or ""):
        return None
    for c in t.get("comments") or []:
        if isinstance(c, dict) and _exempt(str(c.get("body", ""))):
            return None
    links = t.get("links") or {}
    if _bot_ticket_ids([str(x) for x in (links.get("blocked_by") or [])] + o["blocked_by"], read_file, root):
        return None
    return {"kind": "close", "ticket": tid, "summary": str(t.get("summary", ""))[:120], "tags": sorted(names)}


def _calls(toks, ps, depth, out):
    """Append (subcommand, option-dict) for each ticket-CLI `new`/`set` found in one segment."""
    if not toks or depth > MAX_DEPTH:
        return
    head = s1._key(toks[0][0])
    if s1.basename(toks[0][0]).lower() in SCRIPTS:
        idx = 0
    elif head in s1.PYS:
        idx = None
        for j in range(1, min(len(toks), 6)):
            if s1.basename(toks[j][0]).lower() in SCRIPTS:
                idx = j
                break
            if not toks[j][0].startswith("-") and toks[j][0] not in ("utf8",):
                break
        if idx is None:
            return
    elif head in s1.PWSH or head in s1.SHELLS or head == "cmd":
        for t in toks[1:]:
            if PREFILTER.search(t[0]) and " " in t[0]:
                for seg in s1.tokenize(t[0], head in s1.PWSH):
                    _calls(s1._strip_assign(seg, head in s1.PWSH), head in s1.PWSH, depth + 1, out)
        return
    elif head in s1.SIMPLE_WRAPPERS or head == "&":
        return _calls(toks[1:], ps, depth + 1, out)
    else:
        return
    rest = toks[idx + 1:]
    k = 0
    while k < len(rest) and rest[k][0].startswith("-"):
        k += 1
    if k < len(rest) and rest[k][0] in ("new", "set"):
        out.append((rest[k][0], _parse(rest[k + 1:])))


def classify(cmd, ps, cwd=None, root=None, read_file=None):
    """List of findings for a command that files or closes a feature ticket without bot support, else []."""
    if not isinstance(cmd, str) or not PREFILTER.search(cmd) or not root:
        return []
    read_file = read_file or (lambda p: None)
    cwd = cwd or root
    calls = []
    for seg in s1.tokenize(cmd, ps):
        _calls(s1._strip_assign(seg, ps), ps, 0, calls)
    out = []
    for sub, o in calls:
        try:
            f = _judge_new(o, read_file, root, cwd) if sub == "new" else _judge_set(o, read_file, root)
        except Exception:
            f = None
        if f:
            out.append(f)
    return out


def judge(findings, subagent):
    """The row fields for the first finding (a call rarely carries two)."""
    if not findings:
        return None
    f = findings[0]
    what = ("this files a %s ticket tagged feature with no bot-support sub-task linked" % "/".join(
        a for a in AREA_TAGS if a in f["tags"]) if f["kind"] == "file" else
        "%s is being moved to a closing status with no blocking bot-support ticket" % f["ticket"])
    ref = f["ticket"] or "<this ticket>"
    return {"rule": RULE_ID, "kind": f["kind"], "ticket": f["ticket"], "tags": f["tags"],
            "summary": f["summary"], "n": len(findings), "subagent": bool(subagent), "would_deny": False,
            "message": MESSAGE % (what, ref, ref)}


def message(row):
    return row.get("message") or ""


# ---- self-test -------------------------------------------------------------------------------

_TAGS = {"format": 2, "tags": {"3": {"name": "client"}, "9": {"name": "server"}, "10": {"name": "shared"}, "12": {"name": "feature"},
                               "1": {"name": "bug"}, "8": {"name": "tooling"}}}
_STORE = {
    "C:/R/.claude/tickets/tags.json": json.dumps(_TAGS),
    # a feature ticket with a bot blocker
    "C:/R/.claude/tickets/HH-0100.json": json.dumps({"summary": "Guild bank", "tags": [12, 9], "body": "x",
                                                  "links": {"blocked_by": ["HH-0101"]}}),
    "C:/R/.claude/tickets/HH-0101.json": json.dumps({"summary": "Bot support for guild bank (d-175)", "tags": [12, 8],
                                                  "body": "bots deposit", "links": {"blocks": ["HH-0100"]}}),
    # a feature with no blocker
    "C:/R/.claude/tickets/HH-0102.json": json.dumps({"summary": "Dye shop", "tags": [12, 9], "body": "dyes",
                                                  "links": {}}),
    # a feature whose blocker does not mention bots
    "C:/R/.claude/tickets/HH-0103.json": json.dumps({"summary": "Pets", "tags": [12, 9], "body": "pets",
                                                  "links": {"blocked_by": ["HH-0104"]}}),
    "C:/R/.claude/tickets/HH-0104.json": json.dumps({"summary": "Pet table", "tags": [11], "body": "schema"}),
    # exempt by body
    "C:/R/.claude/tickets/HH-0105.json": json.dumps({"summary": "New map tiles", "tags": [12, 9],
                                                  "body": "Art. no bot support (world data only).", "links": {}}),
    # a client-only feature: bots are not a client, so nothing for them to learn
    "C:/R/.claude/tickets/HH-0110.json": json.dumps({"summary": "Dialog restyle", "tags": [12, 3], "body": "x"}),
    # a bug, not a feature
    "C:/R/.claude/tickets/HH-0106.json": json.dumps({"summary": "Crash", "tags": [1, 9], "body": "x"}),
    # a feature that is itself a bot ticket
    "C:/R/.claude/tickets/HH-0107.json": json.dumps({"summary": "Bot host: swarm planner", "tags": [12, 9], "body": "x"}),
    # a feature with only a shared/tooling area
    "C:/R/.claude/tickets/HH-0108.json": json.dumps({"summary": "Build helper", "tags": [12, 8], "body": "x"}),
    # exempt by comment
    "C:/R/.claude/tickets/HH-0109.json": json.dumps({"summary": "Sound pack", "tags": [12, 10], "body": "x",
                                                  "comments": [{"author": "pm", "at": "t", "body": "d-175: exempt, audio only"}]}),
    "C:/R/scratch/body_bot.md": "Adds a market. Bots will need to learn it.",
    "C:/R/scratch/body_plain.md": "Adds a market.",
    "C:/R/scratch/body_exempt.md": "Adds a skin. Bot support: not needed.",
    "C:/R/scratch/rec.json": json.dumps({"summary": "Auction house", "tags": ["feature", "shared"], "body": "x"}),
}


def _read(path):
    return _STORE.get(path.replace("\\", "/"))


R = "C:/R"
CLI = "python .claude/tools/tickets/"

# (name, ps, command, expected (kind, ticket) of the first finding, or None)
SELF_TEST = [
    # must fire
    ("new feature+client no link", False, CLI + 'author.py new --summary "Dye shop" --tags feature,server --severity medium', ("file", "")),
    ("new feature+server tickets.py", False, CLI + 'tickets.py new --summary "Pets" --tags server,feature,docs', ("file", "")),
    ("new with tag ids", False, CLI + 'author.py new --summary "Trade" --tags 12,10', ("file", "")),
    ("new body-file without bots", False, CLI + 'author.py new --summary "Market" --tags feature,server --body-file scratch/body_plain.md', ("file", "")),
    ("new body-file mentioning bots still reminds", False, CLI + 'author.py new --summary "Market" --tags feature,server --body-file scratch/body_bot.md', ("file", "")),
    ("new blocked-by a non-bot ticket", False, CLI + 'tickets.py new --summary "Pets" --tags feature,server --blocked-by HH-0104', ("file", "")),
    ("new from-json", False, CLI + "author.py new --from-json scratch/rec.json", ("file", "")),
    ("new --json before the subcommand", False, CLI + 'author.py --json new --summary "Fishing" --tags feature,server', ("file", "")),
    ("new in ps with & operator", True, '& python .claude/tools/tickets/author.py new --summary "Fishing" --tags feature,server', ("file", "")),
    ("new after cd", False, 'cd /c/p && python -X utf8 .claude/tools/tickets/author.py new --summary "A" --tags feature,server', ("file", "")),
    ("new wrapped in bash -c", False, "bash -c 'python .claude/tools/tickets/author.py new --summary \"A\" --tags feature,server'", ("file", "")),
    ("new wrapped in powershell -Command", True, 'powershell -Command "python .claude/tools/tickets/author.py new --summary A --tags feature,server"', ("file", "")),
    ("set done feature without blocker", False, CLI + "tickets.py set HH-0102 --status done", ("close", "HH-0102")),
    ("set verified, bare number id", False, CLI + "tickets.py set 102 --status verified --link-commit 1a2b3c4", ("close", "HH-0102")),
    ("set in_review", False, CLI + "tickets.py set HH-0102 --status in_review", ("close", "HH-0102")),
    ("set user_review", False, CLI + "tickets.py set HH-0102 --status user_review", ("close", "HH-0102")),
    ("set done with non-bot blocker", False, CLI + "tickets.py set HH-0103 --status done", ("close", "HH-0103")),
    ("set done adding feature tag in same call", False, CLI + "tickets.py set HH-0106 --add-tag feature --status done", ("close", "HH-0106")),
    ("set done with --status=value form", False, CLI + "tickets.py set HH-0102 --status=done", ("close", "HH-0102")),
    ("set done, blocked-by a non-bot ticket in the call", False, CLI + "tickets.py set HH-0102 --blocked-by HH-0104 --status done", ("close", "HH-0102")),
    ("set done chained after a comment", False, CLI + 'tickets.py comment HH-0102 --author pm --body-file x.md && python .claude/tools/tickets/tickets.py set HH-0102 --status done', ("close", "HH-0102")),
    # must not fire
    ("new feature with bot summary", False, CLI + 'author.py new --summary "Bot support for dye shop (d-175)" --tags feature,server --block HH-0102', None),
    ("new feature blocked-by a bot ticket", False, CLI + 'tickets.py new --summary "Guild bank 2" --tags feature,server --blocked-by HH-0101', None),
    ("new feature, exempt body-file", False, CLI + 'author.py new --summary "Skin" --tags feature,server --body-file scratch/body_exempt.md', None),
    ("new bug", False, CLI + 'author.py new --summary "Crash" --tags bug,server', None),
    ("new feature, tooling only", False, CLI + 'author.py new --summary "Script" --tags feature,tooling', None),
    ("new feature, client only (not a bot concern)", False, CLI + 'author.py new --summary "Dialog" --tags feature,client', None),
    ("set done, client-only feature", False, CLI + "tickets.py set HH-0110 --status done", None),
    ("new feature with no area tag", False, CLI + 'author.py new --summary "Idea" --tags feature', None),
    ("new client only", False, CLI + 'author.py new --summary "UI fix" --tags client', None),
    ("set done with bot blocker stored", False, CLI + "tickets.py set HH-0100 --status done", None),
    ("set done adds a bot blocker in the call", False, CLI + "tickets.py set HH-0102 --blocked-by HH-0101 --status done", None),
    ("set done, itself a bot ticket", False, CLI + "tickets.py set HH-0107 --status done", None),
    ("set done, exempt body", False, CLI + "tickets.py set HH-0105 --status done", None),
    ("set done, exempt comment", False, CLI + "tickets.py set HH-0109 --status done", None),
    ("set done, a bug", False, CLI + "tickets.py set HH-0106 --status done", None),
    ("set done, tooling feature", False, CLI + "tickets.py set HH-0108 --status done", None),
    ("set done removing the feature tag", False, CLI + "tickets.py set HH-0102 --remove-tag feature --status done", None),
    ("set in_progress is not a close", False, CLI + "tickets.py set HH-0102 --status in_progress", None),
    ("set open", False, CLI + "tickets.py set HH-0102 --status open", None),
    ("set blocked", False, CLI + "tickets.py set HH-0102 --status blocked", None),
    ("set wont_do", False, CLI + "tickets.py set HH-0102 --status wont_do", None),
    ("set with no status", False, CLI + "tickets.py set HH-0102 --add-tag docs", None),
    ("set unknown ticket", False, CLI + "tickets.py set HH-9999 --status done", None),
    ("list", False, CLI + "tickets.py list --active --tag feature", None),
    ("show", False, CLI + "tickets.py show HH-0102", None),
    ("comment", False, CLI + "tickets.py comment HH-0102 --author pm --body-file x.md", None),
    ("validate", False, CLI + "tickets.py validate", None),
    ("grep prose", False, 'grep -rn "author.py new --tags feature,server" .claude/docs', None),
    ("commit prose", False, 'git commit -m "document tickets.py new --tags feature,server"', None),
    ("echo prose", False, 'echo tickets.py set HH-0102 --status done', None),
    ("other python script", False, "python .claude/tools/build_slot.py make", None),
    ("empty", False, "", None),
]


def run_self_test():
    out = []
    for name, ps, cmd, want in SELF_TEST:
        fs = classify(cmd, ps, cwd=R, root=R, read_file=_read)
        got = (fs[0]["kind"], fs[0]["ticket"]) if fs else None
        ok = got == want
        out.append(("classify: " + name, ok, "" if ok else "got %r want %r" % (got, want)))
    fs = classify(CLI + 'author.py new --summary "A" --tags feature,server; ' + CLI + "tickets.py set 102 --status done",
                  False, cwd=R, root=R, read_file=_read)
    out.append(("classify: two calls, two findings", len(fs) == 2, repr(fs)[:150]))
    out.append(("classify: no tag store -> silent (fail open)", classify(
        CLI + 'author.py new --summary "A" --tags 12,3', False, cwd=R, root=R, read_file=lambda p: None) == [], ""))
    out.append(("classify: unreadable ticket -> silent", classify(
        CLI + "tickets.py set HH-0102 --status done", False, cwd=R, root=R, read_file=lambda p: _STORE.get(p) if p.endswith("tags.json") else None) == [], ""))
    out.append(("classify: non-string", classify(None, False, cwd=R, root=R) == [], ""))
    out.append(("classify: no root", classify(CLI + "tickets.py set 102 --status done", False) == [], ""))
    row = judge(classify(CLI + "tickets.py set 102 --status done", False, cwd=R, root=R, read_file=_read), True)
    out.append(("judge: row and message", bool(row) and row["rule"] == "P1" and row["kind"] == "close" and not row["would_deny"]
                and row["subagent"] and "HH-0102" in row["message"] and "--block HH-0102" in row["message"], repr(row)[:200]))
    row = judge(classify(CLI + 'author.py new --summary "A" --tags feature,server', False, cwd=R, root=R, read_file=_read), False)
    out.append(("judge: file row names the area", bool(row) and row["kind"] == "file" and "server" in row["message"], repr(row)[:200]))
    out.append(("judge: no findings", judge([], False) is None, ""))
    return out
