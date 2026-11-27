"""HH-0211 checkpoint 3: give every client network handler the received size and cast with it.

Mode 2 bulk script (.claude/docs/bulk-scripts-dry-run.md). Two mechanical forms:
  1. Handlers that take the packet with no size get a trailing `uint32_t msg_size` parameter (declaration,
     definition and every call site, the call passing the caller's own size).
  2. Inside each handler named below, `PacketCast<T>(BUF, sizeof(T))` becomes `PacketCast<T>(BUF, SIZE)`.
Handlers that read past their struct are only listed (verify: "BY HAND"); their extra reads are fixed by hand.

    python client_msg_size.py --dry-run     preview, full log
    python client_msg_size.py --verify      consistency and collision scan, no writes
    python client_msg_size.py               apply (refuses unless --verify ran after the last dry run)
"""
import argparse
import os
import re
import sys

try:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
except Exception:
    pass

REPO = r"C:\Users\ShadowEvil\source\Helbreath-Heldenian-Project"
CLIENT = os.path.join(REPO, "sources", "client")
SERVER = os.path.join(REPO, "sources", "server")
SHARED = os.path.join(REPO, "sources", "dependencies", "shared")
LOG_DIR = os.path.join(REPO, ".claude", "scratch", "tools", "bulk")
DRY_LOG = os.path.join(LOG_DIR, "client_msg_size_dry_run.log")
VERIFY_LOG = os.path.join(LOG_DIR, "client_msg_size_verify.log")
FORBIDDEN = ("dialog_box_sys_menu.", "dialog_box_debug_menu.", "menu_tab_kit.")
SIZE_PARAM = "uint32_t msg_size"

# Member and manager handlers: (file, class prefix, name, buffer param, old parameter list).
# The new parameter list appends ", uint32_t msg_size" (add_map_status_info puts it after the data).
MEMBERS = [
    ("game.cpp", "CGame", "init_player_response_handler", "data", "char* data"),
    ("game.cpp", "CGame", "common_event_handler", "data", "char* data"),
    ("game.cpp", "CGame", "log_event_handler", "data", "char* data"),
    ("game.cpp", "CGame", "chat_msg_handler", "packet_data", "char* packet_data"),
    ("game.cpp", "CGame", "init_item_list", "packet_data", "char* packet_data"),
    ("game.cpp", "CGame", "civil_right_admission_handler", "data", "char* data"),
    ("game.cpp", "CGame", "dynamic_object_handler", "data", "char* data"),
    ("game.cpp", "CGame", "noticement_handler", "data", "char* data"),
    ("game.cpp", "CGame", "response_panning_handler", "data", "char* data"),
    ("game.cpp", "CGame", "retrieve_item_handler", "data", "char* data"),
    ("game.cpp", "CGame", "npc_talk_handler", "packet_data", "char* packet_data"),
    ("game.cpp", "CGame", "init_data_response_handler", "packet_data", "char* packet_data"),
    ("game.cpp", "CGame", "motion_event_handler", "packet_data", "char* packet_data"),
    ("game.cpp", "CGame", "add_map_status_info", "data", "const char* data, bool is_last_data"),
    ("quest_manager.cpp", "quest_manager", "handle_quest_counter", "data", "char* data"),
    ("quest_manager.cpp", "quest_manager", "handle_quest_contents", "data", "char* data"),
    ("quest_manager.cpp", "quest_manager", "handle_quest_reward", "data", "char* data"),
    ("quest_manager.cpp", "quest_manager", "handle_quest_completed", "data", "char* data"),
    ("quest_manager.cpp", "quest_manager", "handle_quest_aborted", "data", "char* data"),
    ("fishing_manager.cpp", "fishing_manager", "handle_fish_chance", "data", "char* data"),
    ("fishing_manager.cpp", "fishing_manager", "handle_event_fish_mode", "data", "char* data"),
    ("fishing_manager.cpp", "fishing_manager", "handle_fish_canceled", "data", "char* data"),
    ("fishing_manager.cpp", "fishing_manager", "handle_fish_success", "data", "char* data"),
    ("fishing_manager.cpp", "fishing_manager", "handle_fish_fail", "data", "char* data"),
    ("crafting_manager.cpp", "crafting_manager", "handle_crafting_success", "data", "char* data"),
    ("crafting_manager.cpp", "crafting_manager", "handle_crafting_fail", "data", "char* data"),
    ("crafting_manager.cpp", "crafting_manager", "handle_build_item_success", "data", "char* data"),
    ("crafting_manager.cpp", "crafting_manager", "handle_build_item_fail", "data", "char* data"),
    ("crafting_manager.cpp", "crafting_manager", "handle_portion_success", "data", "char* data"),
    ("crafting_manager.cpp", "crafting_manager", "handle_portion_fail", "data", "char* data"),
    ("crafting_manager.cpp", "crafting_manager", "handle_low_portion_skill", "data", "char* data"),
    ("crafting_manager.cpp", "crafting_manager", "handle_no_matching_portion", "data", "char* data"),
    ("shop_manager.cpp", "shop_manager", "handle_response", "data", "char* data"),
    ("teleport_manager.cpp", "teleport_manager", "handle_teleport_list", "data", "char* data"),
    ("teleport_manager.cpp", "teleport_manager", "handle_charged_teleport", "data", "char* data"),
    ("teleport_manager.cpp", "teleport_manager", "handle_heldenian_teleport_list", "data", "char* data"),
    ("screen_create_account.cpp", "Screen_CreateAccount", "on_net_response", "data", "uint16_t response_type, char* data"),
    ("screen_create_new_character.cpp", "Screen_CreateNewCharacter", "on_net_response", "data", "uint16_t response_type, char* data"),
    ("screen_login.cpp", "Screen_Login", "on_net_response", "data", "uint16_t response_type, char* data"),
    ("screen_select_character.cpp", "Screen_SelectCharacter", "on_net_response", "data", "uint16_t response_type, char* data"),
]
# Handlers that already take the size: only their casts change.
SIZED = [("game.cpp", "CGame", "game_recv_msg_handler", "data", "msg_size")]

# Handlers that get the size but keep their casts: a message the server legitimately sends shorter than the struct
# the client casts (these need the Coordinator's decision, not a refusal):
#   HandleParty: the member list (type 5) with no members is 13 bytes; the first cast is the 14-byte PartyBasic.
#   HandlePlayerStatus: PlayerNotOnGame is sent as the 28-byte PacketNotifyPlayerNotOnGame; the cast is 32 bytes.
#   HandleGrandMagicResult: the server sends the 27-byte header plus 2 bytes per value; with no values the client's
#     29-byte struct (values[1]) does not fit.
KEEP_CASTS = {"HandleParty", "HandlePlayerStatus", "HandleGrandMagicResult"}

# sizeof casts the script leaves alone and why; verify requires the remainder to be exactly these (file, function).
BY_HAND_CASTS = {
    ("game.cpp", "read_map_data"): "walks the map data block with a cursor; gets a size parameter by hand",
}
BY_HAND_CASTS.update({("network_messages_party.cpp", "HandleParty"): "KEEP_CASTS",
                      ("network_messages_player.cpp", "HandlePlayerStatus"): "KEEP_CASTS",
                      ("network_messages_crusade.cpp", "HandleGrandMagicResult"): "KEEP_CASTS"})

# Structs that end in a one-element array standing for a variable tail: their handlers read past the struct.
FLEXIBLE = {"PacketNotifyQueryJoinParty", "PacketNotifyIpAccountInfo", "PacketNotifyPartyList",
            "PacketNotifyGrandMagicResult", "PacketNotifyPlayerProfile", "PacketNotifyNoticeMsg",
            "PacketResponseNoticementText"}

# Declarations: (header, regex matching the old declaration, replacement).
def decl(header, name, old_params, new_params, extra=""):
    pat = r"(?P<pre>[ \t]*%svoid %s\()%s(?P<post>\)[^;\n]*;)" % (extra, re.escape(name), params_regex(old_params))
    return (header, pat, r"\g<pre>%s\g<post>" % new_params)


def params_regex(params):
    # tolerate the legacy "char * data" spacing in headers
    out = []
    for part in params.split(", "):
        toks = re.match(r"(const )?(\w+)\* (\w+)", part)
        if toks:
            out.append(r"%s%s\s*\*\s*%s" % (re.escape(toks.group(1) or ""), toks.group(2), toks.group(3)))
        else:
            out.append(re.escape(part))
    return r",\s*".join(out)


def new_params(name, old):
    if name == "add_map_status_info":
        return "const char* data, uint32_t msg_size, bool is_last_data"
    return old + ", " + SIZE_PARAM


HEADERS = {"CGame": "game.h", "quest_manager": "quest_manager.h", "fishing_manager": "fishing_manager.h",
           "crafting_manager": "crafting_manager.h", "shop_manager": "shop_manager.h",
           "teleport_manager": "teleport_manager.h", "Screen_CreateAccount": "screen_create_account.h",
           "Screen_CreateNewCharacter": "screen_create_new_character.h", "Screen_Login": "screen_login.h",
           "Screen_SelectCharacter": "screen_select_character.h"}

# Call sites of member and manager handlers: (file, exact old, exact new, expected count).
CALLS = [
    ("game.cpp", "\t\tinit_player_response_handler(data);", "\t\tinit_player_response_handler(data, msg_size);", 1),
    ("game.cpp", "\t\tinit_data_response_handler(data);", "\t\tinit_data_response_handler(data, msg_size);", 1),
    ("game.cpp", "screen->on_net_response(response, packet_data)", "screen->on_net_response(response, packet_data, msg_size)", 1),
    ("game_screen.h", "virtual bool on_net_response(uint16_t response_type, char* data) { return false; }",
     "virtual bool on_net_response(uint16_t response_type, char* data, uint32_t msg_size) { return false; }", 1),
    ("network_messages_system.cpp", "game->npc_talk_handler(data);", "game->npc_talk_handler(data, msg_size);", 1),
    ("network_messages_map.cpp", "game->add_map_status_info(data, false);", "game->add_map_status_info(data, msg_size, false);", 1),
    ("network_messages_map.cpp", "game->add_map_status_info(data, true);", "game->add_map_status_info(data, msg_size, true);", 1),
    ("agent_bridge.cpp", "handle_build_item_success(reinterpret_cast<char*>(&packet));",
     "handle_build_item_success(reinterpret_cast<char*>(&packet), sizeof(packet));", 1),
    ("agent_bridge.cpp", "handle_build_item_fail(nullptr);", "handle_build_item_fail(nullptr, 0);", 1),
]
for _m in ("common_event_handler", "motion_event_handler", "log_event_handler", "chat_msg_handler", "init_item_list",
           "civil_right_admission_handler", "retrieve_item_handler", "response_panning_handler", "noticement_handler",
           "dynamic_object_handler"):
    CALLS.append(("screen_on_game_network.cpp", "m_game->%s(data);" % _m, "m_game->%s(data, msg_size);" % _m, 1))
for _m in ("handle_response",):
    CALLS.append(("screen_on_game_network.cpp", "shop_manager::get().%s(data);" % _m, "shop_manager::get().%s(data, msg_size);" % _m, 1))
for _m in ("handle_charged_teleport", "handle_teleport_list", "handle_heldenian_teleport_list"):
    CALLS.append(("screen_on_game_network.cpp", "teleport_manager::get().%s(data);" % _m, "teleport_manager::get().%s(data, msg_size);" % _m, 1))
for _f, _mgr, _names in (("network_messages_quest.cpp", "get_quest_manager",
                          ("handle_quest_counter", "handle_quest_contents", "handle_quest_reward", "handle_quest_completed", "handle_quest_aborted")),
                         ("network_messages_fish.cpp", "get_fishing_manager",
                          ("handle_fish_chance", "handle_event_fish_mode", "handle_fish_canceled", "handle_fish_success", "handle_fish_fail")),
                         ("network_messages_crafting.cpp", "get_crafting_manager",
                          ("handle_crafting_success", "handle_crafting_fail", "handle_build_item_success", "handle_build_item_fail",
                           "handle_portion_success", "handle_portion_fail", "handle_low_portion_skill", "handle_no_matching_portion"))):
    for _m in _names:
        CALLS.append((_f, "screen->%s().%s(data);" % (_mgr, _m), "screen->%s().%s(data, msg_size);" % (_mgr, _m), 1))

CAST_TMPL = r"PacketCast<\s*(?P<t>[\w:]+)\s*>\(\s*%s\s*,\s*sizeof\(\s*(?P=t)\s*\)\s*\)"
PAST_READ = r"\b%s\s*\+|\b%s\s*\[|reinterpret_cast<[^>]*>\(\s*%s\b|memcpy\([^;]*\b%s\b|\bcp\s*=|\b%s\s*\+="


class Edit:
    def __init__(self, tag, path, line, before, after):
        self.tag, self.path, self.line, self.before, self.after = tag, path, line, before, after


def read(path):
    with open(path, "rb") as f:
        raw = f.read()
    bom = raw.startswith(b"\xef\xbb\xbf")
    text = raw[3:].decode("utf-8") if bom else raw.decode("utf-8")
    return text, bom


def read_loose(path):
    """Out-of-scope files are only searched, and a few are not UTF-8."""
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def write(path, text, bom):
    data = text.encode("utf-8")
    with open(path, "wb") as f:
        f.write((b"\xef\xbb\xbf" if bom else b"") + data)


def line_of(text, pos):
    return text.count("\n", 0, pos) + 1


def find_body(text, def_regex):
    """(start, end) of the function whose definition line matches def_regex, end after its closing brace."""
    m = re.search(def_regex, text, re.M)
    if not m:
        return None
    indent = re.match(r"[ \t]*", text[text.rfind("\n", 0, m.start()) + 1:]).group(0)
    close = re.compile(r"^%s\}" % re.escape(indent), re.M)
    c = close.search(text, m.end())
    return (m.start(), c.end()) if c else None


def notify_handlers(texts):
    """NetworkMessageHandlers declared (in the manager, the in-game dispatcher or game.cpp): name -> parameter list."""
    out = {}
    for fname in ("network_message_manager.cpp", "screen_on_game_network.cpp", "game.cpp"):
        for m in re.finditer(r"^\tvoid (\w+)\((CGame\* game, (?:bool \w+, )?char\* data)\);", texts[fname], re.M):
            out[m.group(1)] = m.group(2)
    return out


def plan():
    """Every edit, computed in memory: (new texts, edits, entry counts, problems)."""
    texts, boms = {}, {}
    for name in os.listdir(CLIENT):
        if name.endswith((".cpp", ".h")):
            texts[name], boms[name] = read(os.path.join(CLIENT, name))
    orig = dict(texts)
    edits, counts, problems = [], {}, []

    def sub(tag, fname, pattern, repl, expected, flags=re.M):
        text = texts[fname]
        found = list(re.finditer(pattern, text, flags))
        counts[tag] = counts.get(tag, 0) + len(found)
        if expected is not None and len(found) != expected:
            problems.append("COUNT %s in %s: %d, expected %d" % (tag, fname, len(found), expected))
        for m in found:
            edits.append(Edit(tag, fname, line_of(text, m.start()), m.group(0), m.expand(repl)))
        texts[fname] = re.sub(pattern, repl, text, flags=flags)

    # 1. NetworkMessageHandlers: declarations, definitions, calls
    handlers = notify_handlers(texts)
    for name, params in sorted(handlers.items()):
        newp = params + ", " + SIZE_PARAM
        for fname in ("network_message_manager.cpp", "screen_on_game_network.cpp", "game.cpp"):
            pat = r"^(?P<i>[ \t]*)void %s\(%s\);" % (name, re.escape(params))
            if re.search(pat, texts[fname], re.M):
                sub("decl:" + name, fname, pat, r"\g<i>void %s(%s);" % (name, newp), None)
        defs = [f for f in texts if f.startswith("network_messages_") and f.endswith(".cpp")
                and re.search(r"^[ \t]*void %s\(%s\)\s*$" % (name, re.escape(params)), texts[f], re.M)]
        if len(defs) != 1:
            problems.append("DEFINITION %s found in %d files: %s" % (name, len(defs), defs))
            continue
        sub("def:" + name, defs[0], r"^(?P<i>[ \t]*)void %s\(%s\)(?P<e>\s*)$" % (name, re.escape(params)),
            r"\g<i>void %s(%s)\g<e>" % (name, newp), 1)
        call = r"NetworkMessageHandlers::%s\((?P<a>(?:m_game|this), (?:true, |false, )?data)\)" % name
        n_calls = 0
        for fname in ("network_message_manager.cpp", "screen_on_game_network.cpp", "game.cpp"):
            n_calls += len(re.findall(call, texts[fname]))
            sub("call:" + name, fname, call, r"NetworkMessageHandlers::%s(\g<a>, msg_size)" % name, None)
        if n_calls == 0:
            problems.append("CALL %s: no call site" % name)
        # casts in the definition body
        if name in KEEP_CASTS:
            continue
        body = find_body(texts[defs[0]], r"^[ \t]*void %s\(%s, %s\)\s*$" % (name, re.escape(params), re.escape(SIZE_PARAM)))
        cast_in_body(texts, defs[0], body, "data", "msg_size", "cast:" + name, edits, counts, problems)

    # 2. member and manager handlers: header declaration, definition, body casts
    for fname, cls, name, buf, old in MEMBERS:
        newp = new_params(name, old)
        header = HEADERS[cls]
        extra = r"(?:virtual )?(?:bool|void) " if name == "on_net_response" else ""
        if name == "on_net_response":
            pat = r"(?P<pre>[ \t]*bool on_net_response\()%s(?P<post>\) override;)" % params_regex(old)
        else:
            pat = r"(?P<pre>[ \t]*void %s\()%s(?P<post>\);)" % (re.escape(name), params_regex(old))
        sub("hdecl:%s::%s" % (cls, name), header, pat, r"\g<pre>%s\g<post>" % newp, 1)
        ret = "bool" if name == "on_net_response" else "void"
        dpat = r"^%s %s::%s\(%s\)(?P<e>\s*)$" % (ret, cls, re.escape(name), re.escape(old))
        sub("mdef:%s::%s" % (cls, name), fname, dpat, r"%s %s::%s(%s)\g<e>" % (ret, cls, name, newp), 1)
        body = find_body(texts[fname], r"^%s %s::%s\(%s\)\s*$" % (ret, cls, re.escape(name), re.escape(newp)))
        cast_in_body(texts, fname, body, buf, "msg_size", "mcast:%s::%s" % (cls, name), edits, counts, problems)
    for fname, cls, name, buf, size in SIZED:
        body = find_body(texts[fname], r"^void %s::%s\(" % (cls, name))
        cast_in_body(texts, fname, body, buf, size, "scast:%s::%s" % (cls, name), edits, counts, problems)

    # 3. call sites
    for fname, old, new, expected in CALLS:
        sub("site:" + old.strip()[:60], fname, re.escape(old), new.replace("\\", "\\\\"), expected)

    for name in texts:
        if name.startswith(FORBIDDEN) and texts[name] != orig[name]:
            problems.append("FORBIDDEN file changed: " + name)
    return texts, boms, orig, edits, counts, problems, handlers


def cast_in_body(texts, fname, body, buf, size, tag, edits, counts, problems):
    if body is None:
        problems.append("BODY not found for %s in %s" % (tag, fname))
        return
    s, e = body
    text = texts[fname]
    seg = text[s:e]
    pat = CAST_TMPL % re.escape(buf)
    found = list(re.finditer(pat, seg))
    counts[tag] = counts.get(tag, 0) + len(found)
    for m in found:
        edits.append(Edit(tag, fname, line_of(text, s + m.start()), m.group(0), "PacketCast<%s>(%s, %s)" % (m.group("t"), buf, size)))
    seg = re.sub(pat, lambda m: "PacketCast<%s>(%s, %s)" % (m.group("t"), buf, size), seg)
    texts[fname] = text[:s] + seg + text[e:]


def bodies_to_check(texts, handlers):
    """(file, name, buffer, body text) of every handler the script touches."""
    out = []
    for name, params in handlers.items():
        for f in texts:
            if f.startswith("network_messages_"):
                b = find_body(texts[f], r"^[ \t]*void %s\(%s, %s\)\s*$" % (name, re.escape(params), re.escape(SIZE_PARAM)))
                if b:
                    out.append((f, name, "data", texts[f][b[0]:b[1]], b[0]))
    for fname, cls, name, buf, old in MEMBERS:
        ret = "bool" if name == "on_net_response" else "void"
        b = find_body(texts[fname], r"^%s %s::%s\(%s\)\s*$" % (ret, cls, re.escape(name), re.escape(new_params(name, old))))
        if b:
            out.append((fname, cls + "::" + name, buf, texts[fname][b[0]:b[1]], b[0]))
    return out


def run_dry_run():
    texts, boms, orig, edits, counts, problems, handlers = plan()
    os.makedirs(LOG_DIR, exist_ok=True)
    per_file = {}
    for e in edits:
        per_file.setdefault(e.path, []).append(e)
    with open(DRY_LOG, "w", encoding="utf-8") as log:
        log.write("=== Dry Run: client_msg_size.py ===\n")
        log.write("Notify handlers: %d, member/manager handlers: %d, call-site entries: %d\n\n"
                  % (len(handlers), len(MEMBERS), len(CALLS)))
        log.write("--- Per-file details ---\n")
        for path in sorted(per_file):
            log.write("sources/client/%s: %d edits\n" % (path, len(per_file[path])))
            for e in sorted(per_file[path], key=lambda x: x.line):
                log.write("  L%d [%s]\n    - %s\n    + %s\n" % (e.line, e.tag, " ".join(e.before.split()), " ".join(e.after.split())))
        log.write("\n--- Unused entries (0 matches) ---\n")
        for tag, n in sorted(counts.items()):
            if n == 0 and not tag.startswith(("cast:", "mcast:", "scast:", "decl:", "call:")):
                log.write("  %s\n" % tag)
        log.write("\n--- Problems ---\n")
        for p in problems:
            log.write("  %s\n" % p)
        casts = sum(n for t, n in counts.items() if t.startswith(("cast:", "mcast:", "scast:")))
        log.write("\n--- Summary ---\nWould change: %d edits (%d casts) across %d files; %d problem(s)\n"
                  % (len(edits), casts, len(per_file), len(problems)))
    casts = sum(n for t, n in counts.items() if t.startswith(("cast:", "mcast:", "scast:")))
    print("dry run: %d edits (%d casts) across %d files; %d problem(s); log %s"
          % (len(edits), casts, len(per_file), len(problems), DRY_LOG))
    for p in problems:
        print("  " + p)
    return 1 if problems else 0


def enclosing_function(text, pos):
    """Name of the function whose definition precedes pos (a line opening a definition, at any indent)."""
    head = text[:pos]
    for m in reversed(list(re.finditer(r"^[ \t]*[\w:<>\*& ]+?\b(?:\w+::)?(\w+)\([^;{}]*\)\s*(?:const\s*)?(?:override\s*)?\r?\n[ \t]*\{", head, re.M))):
        if m.group(1) not in ("if", "for", "while", "switch", "catch", "return"):
            return m.group(1)
    return "?"


def run_verify():
    texts, boms, orig, edits, counts, problems, handlers = plan()
    out = ["=== Verify: client_msg_size.py ===", ""]
    issues = list(problems)

    # every sizeof cast left anywhere in the client must be one of the by-hand set
    remaining = {}
    for fn, text in texts.items():
        for m in re.finditer(r"PacketCast<\s*([\w:]+)\s*>\(\s*([^,()]+?)\s*,\s*sizeof\(", text):
            func = enclosing_function(text, m.start())
            remaining.setdefault((fn, func), []).append(line_of(text, m.start()))
    for key, lines in sorted(remaining.items()):
        if key not in BY_HAND_CASTS:
            issues.append("UNSWAPPED sizeof cast in %s %s at line(s) %s" % (key[0], key[1], lines))
    for key in BY_HAND_CASTS:
        if key not in remaining:
            issues.append("BY_HAND_CASTS entry %s %s has no sizeof cast left (stale entry)" % key)

    # msg_size shadowing, and handlers that read past their struct
    bodies = bodies_to_check(texts, handlers)
    by_hand = []
    for f, name, buf, body, start in bodies:
        inner = body.split("\n", 1)[1] if "\n" in body else ""
        if re.search(r"\b(?:uint32_t|size_t|int|auto)\s+msg_size\b", inner):
            issues.append("SHADOW msg_size declared inside %s %s" % (f, name))
        reasons = []
        uses = [l.strip() for l in inner.split("\n")
                if re.search(r"\b%s\b" % re.escape(buf), l) and "PacketCast<" not in l
                and not re.search(r"\(\s*%s\s*,\s*msg_size" % re.escape(buf), l)]
        if uses:
            reasons.append("buffer used outside its cast: " + " | ".join(u[:90] for u in uses))
        types = re.findall(r"PacketCast<\s*hb::net::(\w+)\s*>", body)
        for t in types:
            if t.endswith("Header") and t not in ("PacketHeader",):
                reasons.append("casts %s (a header with a tail)" % t)
            if t in FLEXIBLE:
                reasons.append("casts %s (one-element tail array)" % t)
        if re.search(r"\bfor\s*\([^;]*;[^;]*(?:pkt|list|header|hdr)->\w+", body):
            reasons.append("loop bounded by a packet field")
        if reasons:
            by_hand.append((f, name, reasons))

    # every call of a touched name in the client now passes the size; comments are ignored. The server has
    # functions of the same names (npc_talk_handler) that are not these, so only the shared and SFML trees are
    # searched outside the client, for declarations.
    names = list(handlers) + [m[2] for m in MEMBERS]
    for fn, text in texts.items():
        path = os.path.join(CLIENT, fn)
        text = re.sub(r"//[^\n]*", "", text)
        for name in names:
            for m in re.finditer(r"\b%s\(([^()]*(?:\([^()]*\))?[^()]*)\)" % re.escape(name), text):
                args = m.group(1)
                if "msg_size" in args or "uint32_t" in args or "sizeof(packet)" in args or ", 0" in args:
                    continue
                issues.append("OLD ARITY %s:%d: %s" % (os.path.relpath(path, REPO), line_of(text, m.start()),
                                                      " ".join(m.group(0).split())[:120]))

    # shared and sfml_engine: a name the script changes must not be declared there
    for root, label in ((SHARED, "SHARED"), (os.path.join(REPO, "sources", "sfml_engine"), "SFMLEngine")):
        for dirpath, _, files in os.walk(root):
            for fn in files:
                if fn.endswith((".cpp", ".h")):
                    t = read_loose(os.path.join(dirpath, fn))
                    for name in names:
                        if re.search(r"\b%s\s*\(" % re.escape(name), t):
                            issues.append("[%s] %s appears in %s" % (label, name, fn))

    out.append("--- Issues ---")
    out += ["  " + i for i in issues] or ["  none"]
    out.append("")
    out.append("--- BY HAND: handlers to review for reads past their struct (%d) ---" % len(by_hand))
    for f, name, reasons in by_hand:
        out.append("  %s %s" % (f, name))
        for r in reasons:
            out.append("      %s" % r[:300])
    out.append("")
    out.append("--- sizeof casts left by design (%d functions) ---" % len(BY_HAND_CASTS))
    for key, why in sorted(BY_HAND_CASTS.items()):
        out.append("  %s %s: %s, lines %s" % (key[0], key[1], why, remaining.get(key)))
    out.append("")
    out.append("--- Summary ---")
    out.append("%d edits checked, %d issue(s), %d by-hand handler(s)" % (len(edits), len(issues), len(by_hand)))
    os.makedirs(LOG_DIR, exist_ok=True)
    with open(VERIFY_LOG, "w", encoding="utf-8") as log:
        log.write("\n".join(out) + "\n")
    print("verify: %d edits, %d issue(s), %d by-hand handler(s); log %s"
          % (len(edits), len(issues), len(by_hand), VERIFY_LOG))
    for i in issues:
        print("  " + i)
    return 1 if issues else 0


def run_apply(skip_verify):
    if not skip_verify:
        if not os.path.exists(VERIFY_LOG) or not os.path.exists(DRY_LOG) or os.path.getmtime(VERIFY_LOG) < os.path.getmtime(DRY_LOG):
            print("refused: run --dry-run, then --verify, before applying")
            return 1
        with open(VERIFY_LOG, encoding="utf-8") as f:
            if "--- Issues ---\n  none\n" not in f.read():
                print("refused: the last --verify reported issues")
                return 1
    texts, boms, orig, edits, counts, problems, handlers = plan()
    if problems:
        print("refused: %d problem(s); run --dry-run" % len(problems))
        return 1
    changed = 0
    for name, text in texts.items():
        if text != orig[name]:
            write(os.path.join(CLIENT, name), text, boms[name])
            changed += 1
    print("applied: %d edits across %d files" % (len(edits), changed))
    return 0


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--dry-run", action="store_true", help="Preview changes without modifying files")
    parser.add_argument("--verify", action="store_true", help="Scan for consistency problems and collisions")
    parser.add_argument("--skip-verify", action="store_true", help="Apply without requiring prior --verify")
    args = parser.parse_args()
    if args.verify:
        return run_verify()
    if args.dry_run:
        return run_dry_run()
    return run_apply(args.skip_verify)


if __name__ == "__main__":
    sys.exit(main())
