"""U1: every part of the bot host's behaviour is tunable (user, 2026-12-06, d-167 in
.claude/docs/decisions/bot-behaviour.md): "Every part of the bots behavior should be tunable". Every
behaviour constant in sources/bot_host/ (thresholds, timings, chances, weights, caps, back-offs, stat
plans, item and price rules, courtesy and survival rules) is read from bots.json with today's value as
its default. Protocol and server-safety limits (motion timing floors, message layouts) stay in code.

Classification: (c) partly checkable. The hook reads the ADDED text of an edit (net of the text it
replaced, per kind) to the bot host's behaviour code and reports four kinds:
  constexpr  a new `constexpr <number type> name = <expression with a numeric literal>;`
  compare    a relational comparison (< <= > >=) against a numeric literal other than 0, 1, 2 and -1
             (`hp < 2.5 * threat` and `x > 30` fire; `size() > 0`, `dist <= 1`, `count < 2` do not)
  random     a numeric literal other than 0, 1, 2, -1 in the arguments of random_between, chance,
             uniform_int_distribution or uniform_real_distribution (a chance or a range is a tunable)
  time       a millisecond literal of 3+ digits added to `now` or assigned/compared to a `*_ms` name
             (a constexpr declaration counts once, as constexpr)
Comments and string literals are blanked first (hooklib/cpp_text.py). A line that carries the
comment tag `// fixed: <reason>` or `/* fixed: <reason> */` (also `floor:`, `protocol:`, `wire:`) on
any line the matched site spans is exempt; a tag inside a string does not count. That is how a
protocol or server-safety limit stays in code on purpose.
Not covered: a file whose stem is one of the families bot_config, bot_wire, bot_net, bot_handshake,
bot_credentials, bot_sqlite, bot_log, bot_walk_test, bot_brain_check, or starts with one plus `_`
(bot_log_channels yes, bot_network no), main.cpp, and any file that is not .cpp/.h/.hpp (*.bak_*).
Input over 200,000 characters or with over 64 raw-string openers is not scanned (too_large row).

NOT checkable, and why: whether a constant is a behaviour or a protocol/data id (`item_type = 1` is
data; the hook sees only a number); a member default (`int x = 5;`), a bare literal in an argument or
arithmetic that is not a comparison, a threshold hidden in a function the edit does not show; whether
the constant was then wired into bots.json and validated (that is a cross-file question); writes
through Bash or scripts. A build-time check fits that part better: bots.json's schema/defaults
documentation against the settings structs (key-for-key), and a tree scan counting the same kinds per
file so the number may only go down (replay_u1.py --tree) as B9 (HH-0671) migrates the backlog.

classify() is pure; the live hook and the replay both call it.
"""
import re

from hooklib.cpp_text import code_only, comments_only

RULE_ID = "U1"
PREFIX = "sources/bot_host/"
EXTS = (".cpp", ".h", ".hpp")
# A file is excluded when its stem is one of these or starts with one followed by `_`
# (`bot_log` covers `bot_log_channels`, `bot_net` covers `bot_net_x`; `bot_network` is NOT covered).
EXCLUDE_FAMILIES = ("bot_config", "bot_wire", "bot_net", "bot_handshake", "bot_credentials", "bot_sqlite",
                    "bot_log", "bot_walk_test", "bot_brain_check")
EXCLUDE_STEMS = ("main",)
KINDS = ("compare", "constexpr", "random", "time")
MAX_CHARS = 200000  # an edit or original over this is not scanned (regex input cap); the row says too_large

_NUM = r"-?(?:\d+\.\d*|\.\d+|\d+)(?:[eE][-+]?\d+)?[fFuUlL]*"
_CONSTEXPR = re.compile(
    r"\bconstexpr\s+(?:const\s+)?(?P<type>auto"
    r"|(?:unsigned|signed)(?:\s+(?:long\s+long|long|short|int|char))?"
    r"|long\s+long(?:\s+int)?|long\s+double|int|long|short|float|double"
    r"|(?:std::)?size_t|(?:std::)?u?int(?:8|16|32|64)_t|bot_time|std::chrono::\w+)"
    r"\s+(?P<name>\w+)\s*(?:=|\{)\s*(?P<val>[^;{}]{1,300})[;}]")
_DIGIT_SEP = re.compile(r"(?<=[0-9a-fA-F])(?<!\bu8)'(?=[0-9a-fA-F])")
_AUTO_OK = re.compile(r"\s*(?:" + _NUM + r"|std::chrono::\w+\s*[({].*)\s*", re.S)
_COMPARE = re.compile(r"(?<=[\w)\]])\s(<=|>=|<|>)\s(" + _NUM + r")(?![\w.]*>)(?!\w)")
_RANDOM = re.compile(r"\b(random_between|chance|uniform_int_distribution|uniform_real_distribution)\b")
_TIME_NOW = re.compile(r"\bnow\s*[+-]\s*(\d{3,})\b(?!\s*\*)")
_TIME_NAME = re.compile(r"\b\w+_ms\s*(?:=|\+=|-=|<=|>=|<|>)\s*(\d{3,})\b(?!\s*\*)")
_NUM_TOKEN = re.compile(r"(?<![\w.])" + _NUM + r"(?![\w.])")
_EXEMPT = re.compile(r"(?://|/\*)\s*(?:fixed|floor|protocol|wire)\s*:")
_TRIVIAL = frozenset(("0", "1", "2", "-1", "0.0", "1.0", "2.0", "-1.0", "0.", "1.", "2.", "0f", "1f", "2f", "0u", "1u", "2u"))

MSG = ("U1 (d-167): %s adds a hard-coded behaviour value to the bot host (%s%s). Every behaviour constant is read "
       "from bots.json with today's value as its default, validated on load and documented for hosters: add the "
       "key to the settings struct in bot_config.h and read it from there. A protocol or server-safety limit "
       "stays in code: tag its line `// fixed: <reason>`. (Log-only.)")


def applies(rel):
    """True for a bot host behaviour source or header (relative path)."""
    if not rel:
        return False
    r = rel.replace("\\", "/").lower()
    if not r.startswith(PREFIX) or r.count("/") != PREFIX.count("/") or not r.endswith(EXTS):
        return False
    stem = r.rsplit("/", 1)[-1].rsplit(".", 1)[0]
    if stem in EXCLUDE_STEMS:
        return False
    return not any(stem == f or stem.startswith(f + "_") for f in EXCLUDE_FAMILIES)


def _nontrivial(literal):
    return literal.rstrip("fFuUlL") not in _TRIVIAL and literal not in _TRIVIAL


def _args(code, start):
    """The text of the first balanced (...) group at or after `start`, or ''."""
    i = code.find("(", start)
    if i < 0:
        return ""
    depth = 0
    for j in range(i, min(len(code), i + 400)):
        c = code[j]
        if c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
            if depth == 0:
                return code[i + 1:j]
    return ""


MAX_RAW_OPENERS = 64  # code_only's raw-string alternative is quadratic in the number of `R"` openers


def unscannable(text):
    """True when `text` is over the regex input cap or holds a contrived number of raw-string openers."""
    return len(text) > MAX_CHARS or text.count('R"') > MAX_RAW_OPENERS


def scan(text):
    """{kind: [name, ...]} for the sites in `text` (comments and strings blanked, tagged lines skipped)."""
    found = {k: [] for k in KINDS}
    if not text:
        return found
    if unscannable(text):
        return found  # classify() reports this as too_large; a direct caller gets no sites
    text = _DIGIT_SEP.sub("0", text)  # 15'000 is a number, not the start of a char literal (same length)
    code = code_only(text)
    tag_lines = comments_only(text).split("\n")  # the tag counts in a comment only, never in a string
    starts = []
    pos = 0
    for ln in tag_lines:
        starts.append(pos)
        pos += len(ln) + 1

    def line_of(offset):
        lo, hi = 0, len(starts) - 1
        while lo < hi:
            mid = (lo + hi + 1) // 2
            if starts[mid] <= offset:
                lo = mid
            else:
                hi = mid - 1
        return lo

    def exempt(first, last=None):
        """True when a tag sits on any line from the one holding `first` to the one holding `last`."""
        a = line_of(first)
        b = line_of(first if last is None else max(first, last - 1))
        return any(_EXEMPT.search(tag_lines[i]) for i in range(a, b + 1))

    for m in _CONSTEXPR.finditer(code):
        if m.group("type") == "auto" and not _AUTO_OK.fullmatch(m.group("val")):
            continue  # auto only when the initialiser is a number or a std::chrono value
        value = re.sub(r"sizeof\s*\([^()]*(?:\([^()]*\)[^()]*)*\)|\[[^\]]*\]", " ", m.group("val"))
        if any(t not in ("0", "1") for t in _NUM_TOKEN.findall(value)) and not exempt(m.start(), m.end()):
            found["constexpr"].append(m.group("name"))
    for m in _COMPARE.finditer(code):
        line_start = code.rfind("\n", max(0, m.start() - 200), m.start()) + 1 or max(0, m.start() - 200)
        head = code[line_start:m.start()].lstrip()
        if head.startswith(("#", "static_assert", "template", "case ")) or "template" in head[:9]:
            continue
        if head.endswith(("size()", "length()", "count()")):
            continue  # a container-shape check, not a behaviour threshold
        if _nontrivial(m.group(2)) and not exempt(m.start(), m.end()):
            found["compare"].append(m.group(2))
    for m in _RANDOM.finditer(code):
        arg_text = _args(code, m.end())
        lits = [t for t in _NUM_TOKEN.findall(arg_text) if _nontrivial(t)]
        if lits and not exempt(m.start(), m.end() + len(arg_text) + 2):
            found["random"].append("%s(%s)" % (m.group(1), lits[0]))
    for rx in (_TIME_NOW, _TIME_NAME):
        for m in rx.finditer(code):
            line_start = code.rfind("\n", max(0, m.start() - 200), m.start()) + 1 or max(0, m.start() - 200)
            if "constexpr" in code[line_start:m.start()]:
                continue  # a constexpr declaration is already the constexpr kind
            if not exempt(m.start(), m.end()):
                found["time"].append(m.group(1))
    return found


def counts(text):
    return {k: len(v) for k, v in scan(text).items()}


def classify(rel, pairs):
    """The hit for one write, or None. `pairs` is [(new_text, old_text)]; a kind fires when the new
    text has more sites of it than the old text (net added)."""
    if not applies(rel):
        return None
    if any(unscannable(new) or unscannable(old) for new, old in pairs):
        return {"rule": RULE_ID, "path": rel.replace("\\", "/"), "kinds": ["too_large"], "n_added": 0,
                "counts": {}, "names": []}
    total = {}
    names = []
    for new, old in pairs:
        f_new = scan(new)
        if not any(f_new.values()):
            continue
        n_old = counts(old)
        for k in KINDS:
            extra = len(f_new[k]) - n_old[k]
            if extra > 0:
                total[k] = total.get(k, 0) + extra
                names.extend(f_new[k])
    if not total:
        return None
    return {"rule": RULE_ID, "path": rel.replace("\\", "/"), "kinds": sorted(total),
            "n_added": sum(total.values()), "counts": total, "names": sorted(set(names))[:8]}


def message(hit):
    if hit["kinds"] == ["too_large"]:
        return ("U1: %s was not checked: the edit or its original is over %d characters or holds over %d raw-string "
                "openers. Run replay_u1.py --tree for the whole-file count." % (hit["path"], MAX_CHARS, MAX_RAW_OPENERS))
    return MSG % (hit["path"], ", ".join(hit["kinds"]), "; " + ", ".join(hit["names"]) if hit.get("names") else "")


B = "sources/bot_host/bot_survival.cpp"
# (name, rel, [(new, old)], expected subset of the hit, or None for no hit)
SELF_TEST = [
    # --- must fire
    ("constexpr int fires", B, [("constexpr int retry_limit = 5;\n", "")], {"kinds": ["constexpr"], "names": ["retry_limit"]}),
    ("constexpr bot_time product fires", B, [("constexpr bot_time pause_ms = 5 * 60 * 1000;\n", "")], {"kinds": ["constexpr"]}),
    ("constexpr double fires", B, [("constexpr double hit_chance = 0.6;   // x\n", "")], {"kinds": ["constexpr"]}),
    ("constexpr size_t fires", B, [("constexpr std::size_t tries = 5;\n", "")], {"kinds": ["constexpr"]}),
    ("constexpr static in function fires", B, [("\tstatic constexpr int cap = 12;\n", "")], {"kinds": ["constexpr"]}),
    ("compare float fires", B, [("if (view.hp < 2.5 * view.threat) go();\n", "")], {"kinds": ["compare"]}),
    ("compare int fires", B, [("if (distance > 30) go();\n", "")], {"kinds": ["compare"]}),
    ("compare <= fires", B, [("while (tries <= 8) ++tries;\n", "")], {"kinds": ["compare"]}),
    ("random_between literal fires", B, [("auto s = random_between(context.random, 5, 15);\n", "")], {"kinds": ["random"]}),
    ("chance literal fires", B, [("if (chance(context.random, 0.15)) go();\n", "")], {"kinds": ["random"]}),
    ("uniform_int_distribution literal fires", B, [("std::uniform_int_distribution<bot_time>(150, 500)(random);\n", "")], {"kinds": ["random"]}),
    ("uniform_real_distribution literal fires", B, [("std::uniform_real_distribution<double> d(0.8, 1.2);\n", "")], {"kinds": ["random"]}),
    ("time now + literal fires", B, [("m_next_ms = now + 5000;\n", "")], {"kinds": ["time"]}),
    ("time _ms = literal fires", B, [("m_wait_ms = 15000;\n", "")], {"kinds": ["time"]}),
    ("header covered", "sources/bot_host/bot_planner.h", [("constexpr int danger_margin = 8;\n", "")], {"kinds": ["constexpr"]}),
    ("windows slashes covered", "sources\\bot_host\\bot_planner.h", [("constexpr int danger_margin = 8;\n", "")], {"kinds": ["constexpr"]}),
    ("added next to old one fires", B, [("constexpr int a = 5;\nconstexpr int b = 6;\n", "constexpr int a = 5;\n")], {"counts": {"constexpr": 1}}),
    ("multiedit second edit fires", B, [("x = 1;\n", "x = 2;\n"), ("constexpr int z = 9;\n", "")], {"kinds": ["constexpr"]}),
    ("multi-line random call fires", B, [("auto s = random_between(\n\tcontext.random, 5,\n\t15);\n", "")], {"kinds": ["random"]}),
    # --- must not fire
    ("constexpr string_view silent", B, [("constexpr std::string_view prefix = \"npc.\";\n", "")], None),
    ("constexpr without a literal silent", B, [("constexpr int n = sizeof(int);\n", "")], None),
    ("constexpr from a name only silent", B, [("constexpr int n = other_limit;\n", "")], None),
    ("fixed tag exempts", B, [("constexpr int consumable_type = 1;   // fixed: items.item_type of potions\n", "")], None),
    ("floor tag exempts", B, [("constexpr bot_time min_swing_ms = 300;   // floor: server motion timing\n", "")], None),
    ("protocol tag exempts compare", B, [("if (len > 12) return;   // protocol: header size\n", "")], None),
    ("compare against 0 silent", B, [("if (view.hp > 0 && n >= 1 && d <= 1 && k != -1 && j > -1) go();\n", "")], None),
    ("constexpr sizeof arithmetic silent", B, [("constexpr std::size_t entries = sizeof(r.entries) / sizeof(r.entries[0]);\n", "")], None),
    ("constexpr 0 or 1 silent", B, [("constexpr int none = 0;\nconstexpr int one = 1;\n", "")], None),
    ("size() compare silent", B, [("if (values.size() >= 5 && v.size() < 12) go();\n", "")], None),
    # --- review fixes
    ("constexpr std::uint64_t fires", B, [("constexpr std::uint64_t consumable_stack = 10;\n", "")], {"kinds": ["constexpr"], "names": ["consumable_stack"]}),
    ("constexpr std::int32_t / uint8_t fires", B, [("constexpr std::int32_t a = 7;\nconstexpr uint8_t b = 9;\n", "")], {"counts": {"constexpr": 2}}),
    ("constexpr bare unsigned fires", B, [("constexpr unsigned cap = 12;\nconstexpr unsigned long n = 40;\n", "")], {"counts": {"constexpr": 2}}),
    ("constexpr long long fires", B, [("constexpr long long big = 5000000000;\n", "")], {"kinds": ["constexpr"]}),
    ("constexpr auto number fires", B, [("constexpr auto retries = 5;\nconstexpr auto g = 0.75;\n", "")], {"counts": {"constexpr": 2}}),
    ("constexpr auto chrono fires", B, [("constexpr auto pause = std::chrono::seconds(30);\n", "")], {"kinds": ["constexpr"]}),
    ("constexpr auto other silent", B, [("constexpr auto f = make_thing(5);\nconstexpr auto s = std::string_view(\"x5\");\n", "")], None),
    ("exclusion family covers suffix", "sources/bot_host/bot_log_channels.h", [("constexpr int a = 5;\n", "")], None),
    ("exclusion family covers cpp", "sources/bot_host/bot_net.cpp", [("constexpr int a = 5;\n", "")], None),
    ("exclusion family keeps a lookalike", "sources/bot_host/bot_network_x.cpp", [("constexpr int a = 5;\n", "")], {"kinds": ["constexpr"]}),
    ("exclusion bot_config_x covered by family", "sources/bot_host/bot_config_defaults.h", [("constexpr int a = 5;\n", "")], None),
    ("wrapped declaration, tag on continuation line", B, [("constexpr bot_time long_name_ms =\n\t5 * 60 * 1000;   // fixed: server floor\n", "")], None),
    ("wrapped declaration, tag on first line", B, [("constexpr bot_time long_name_ms =   // floor: x\n\t5 * 60 * 1000;\n", "")], None),
    ("tag on the NEXT statement does not exempt", B, [("constexpr int a = 5;\nconstexpr int b = 1;   // fixed: id\n", "")], {"counts": {"constexpr": 1}}),
    ("tag in a string does not exempt", B, [("constexpr int a = 5; log(\"// fixed: x\");\n", "")], {"kinds": ["constexpr"]}),
    ("tag in a raw string does not exempt", B, [("constexpr int a = 5; auto s = R\"(// fixed: x)\";\n", "")], {"kinds": ["constexpr"]}),
    ("block comment tag exempts", B, [("constexpr int a = 5;   /* fixed: wire id */\n", "")], None),
    ("wrapped random call, tag on last line", B, [("auto s = random_between(\n\tr, 5,\n\t15);   // fixed: protocol window\n", "")], None),
    ("digit separator constexpr fires", B, [("constexpr bot_time pause_ms = 15'000;\n", "")], {"kinds": ["constexpr"]}),
    ("digit separator no char-literal swallow", B, [("constexpr int a = 1'000'000;\nint b = 3;\nconstexpr int c = 77;\n", "")], {"counts": {"constexpr": 2}}),
    ("digit separator in time fires", B, [("m_wait_ms = 15'000;\n", "")], {"kinds": ["time"]}),
    ("char literal still blanked", B, [("char c = 'a'; if (x > 'z') go(); u8'a';\n", "")], None),
    ("input over the cap reported", B, [("constexpr int a = " + "1" * (MAX_CHARS) + ";\n", "")], {"kinds": ["too_large"]}),
    ("many raw-string openers reported", B, [('R"x(' * 100, "")], {"kinds": ["too_large"]}),
    ("a few raw strings still scanned", B, [('auto s = R"(a)"; constexpr int n = 9;\n', "")], {"kinds": ["constexpr"]}),
    ("compare against 2 silent", B, [("if (count < 2 || n >= 2.0) go();\n", "")], None),
    ("constexpr _ms counted once", B, [("constexpr bot_time pause_ms = 5000;\n", "")], {"counts": {"constexpr": 1}}),
    ("compare against a name silent", B, [("if (hp < max_hp * limits.rest_below_hp) go();\n", "")], None),
    ("equality with literal silent", B, [("if (item_type == 3 || n != 7) go();\n", "")], None),
    ("template brackets silent", B, [("std::vector<int> a; std::array<int, 8> b; static_cast<int>(x);\n", "")], None),
    ("random with names only silent", B, [("auto s = random_between(context.random, low, high);\n", "")], None),
    ("random 0 and 1 silent", B, [("auto s = random_between(context.random, 0, 1);\n", "")], None),
    ("time unit conversion silent", B, [("auto ms = seconds * 1000;\nauto t = now + seconds * 1000;\n", "")], None),
    ("time small literal silent", B, [("m_x_ms = 10;\n", "")], None),
    ("comment silent", B, [("// constexpr int old_limit = 5; if (x > 30) now + 5000\n/* random_between(r, 5, 15) */\n", "")], None),
    ("string silent", B, [("log(\"hp > 30 and now + 5000\");\n", "")], None),
    ("moved text silent", B, [("constexpr int a = 5;\n", "constexpr int a = 5;\n")], None),
    ("removal silent", B, [("x = 1;\n", "constexpr int a = 5;\nif (d > 30) go();\n")], None),
    ("bot_config excluded", "sources/bot_host/bot_config.h", [("int retry = 5;\nconstexpr int a = 5;\n", "")], None),
    ("bot_wire excluded", "sources/bot_host/bot_wire.h", [("constexpr int header_size = 12;\n", "")], None),
    ("bot_net excluded", "sources/bot_host/bot_net.cpp", [("constexpr int port = 9909;\n", "")], None),
    ("walk test excluded", "sources/bot_host/bot_walk_test.cpp", [("constexpr int n = 5;\n", "")], None),
    ("bak file excluded", "sources/bot_host/bot_planner.cpp.bak_33c13c7a", [("constexpr int n = 5;\n", "")], None),
    ("server code out of scope", "sources/server/game.cpp", [("constexpr int n = 5;\n", "")], None),
    ("other folder out of scope", "sources/bot_host/sub/x.cpp", [("constexpr int n = 5;\n", "")], None),
    ("empty path silent", "", [("constexpr int n = 5;\n", "")], None),
    ("garbage text fails open", B, [("\x00\xff(((", "")], None),
    ("too large reported", B, [("x" * (MAX_CHARS + 1), "")], {"kinds": ["too_large"]}),
]


def run_self_test():
    """[(name, ok, detail)] for every case."""
    out = []
    for name, rel, pairs, want in SELF_TEST:
        try:
            hit = classify(rel, pairs)
        except Exception as e:  # a rule must never raise on odd input
            out.append((name, False, "raised %r" % (e,)))
            continue
        if want is None:
            ok = hit is None
        else:
            ok = hit is not None and all(hit.get(k) == v for k, v in want.items())
        if ok and hit is not None:
            message(hit)
        out.append((name, ok, "" if ok else "got %r" % (hit,)))
    return out
