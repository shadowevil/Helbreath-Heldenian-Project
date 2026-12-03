"""Validate enUS catalogs, referenced keys and literal text at named UI/notice sinks.

The scanner reads source before preprocessing and treats server_text namespace aliases
as file-wide. Beyond the named key sources, it does not resolve variables, macros,
aliases to renderers or arbitrary C++ expressions. Keep reviewing those paths for
unlocalized text.
"""

from collections import Counter
from contextlib import closing
import json
from pathlib import Path
import re
import sqlite3
import sys


ROOT = Path(__file__).resolve().parents[2]
CLIENT_DATA = Path("staged/client/data/general")
CLIENT_CATALOG = CLIENT_DATA / "localization/client.jsonl"
SERVER_CATALOG = Path("sources/database/gamedata/localization.data.sql")
MAP_INVENTORY = Path("sources/database/mapinfo/maps.data.sql")
AFFIX_ENUMS = Path("sources/dependencies/shared/item/item_attributes.h")
TESTER_AFFIXES = Path("sources/client/dialog_box_item_creator.cpp")
NOTICE_SENDER = Path("sources/server/notify_sender.cpp")
FLOATING_TEXT = Path("sources/client/floating_text_manager.cpp")
SPLASH_SCREEN = Path("sources/client/screen_splash.cpp")
BOOTSTRAP = Path("sources/client/wmain.cpp")
# Each row records [path, sink, 1-based argument, literal text, count].
# Remove rows or reduce counts when these existing literals are localized.
LITERAL_BASELINE = Path("sources/build_tools/localization_literal_baseline.jsonl")
DOTTED_KEY = re.compile(r"[a-z0-9_]+(?:\.[a-z0-9_]+)+")
UNIQUE_NAME = re.compile(r"[a-z0-9_]+")
MAP_ROW = re.compile(r"^INSERT INTO \"maps\" \(\"map_name\", [^)]*\) VALUES \('([A-Za-z0-9_]{1,10})', ")


# Literal-bearing declarations used by consumers that pass a variable to a lookup.
# Each initializer contains keys only, along with its non-string fields.
KEY_TABLES = {
    Path("sources/client/dialog_text_content.cpp"): (
        "crusade_dialog_keys", "help_dialog_keys", "game_message_keys",
    ),
    Path("sources/client/screen_create_new_character.cpp"): (
        "row_label_keys", "vital_label_keys", "row_help_keys",
    ),
    Path("sources/client/screen_login.cpp"): ("labels", "help_key"),
    Path("sources/client/screen_main_menu.cpp"): ("items",),
    Path("sources/client/screen_quit.cpp"): ("message",),
    NOTICE_SENDER: ("npc_talk_keys", "ability_status_keys", "ability_type_keys", "default_body_key", "enemy_reward_keys", "criminal_capture_keys", "pk_penalty_keys"),
}
BAKED_BUTTONS = Path("sources/client/panel_kit.cpp")
LOGIN_RESULTS = Path("sources/client/overlay_log_res_msg.cpp")
EVENT_COMMAND = Path("sources/server/game_cmd_event.cpp")
# Name, number of fields, zero-based key field, and owning catalog.
KEY_ARRAY_ROWS = {
    Path("sources/client/dialog_box.cpp"): ("tall_titles", 3, 1, CLIENT_CATALOG),
    EVENT_COMMAND: ("events", 3, 1, SERVER_CATALOG),
}
COUNT_SUFFIXES = (".one", ".other")

# Tokenize strings and comments together so apparent calls inside them are ignored.
CPP_TOKEN = re.compile(
    r'(?P<comment>//[^\n]*|/\*.*?\*/)'
    r'|(?P<raw>(?:u8|[uUL])?R"(?P<delimiter>[^ ()\\\t\r\n]{0,16})\('
    r'(?P<body>.*?)\)(?P=delimiter)")'
    r'|(?P<string>(?:u8|[uUL])?"(?:[^"\\\n]|\\.)*")'
    r"|(?:u8|[uUL])?'(?:[^'\\\n]|\\.)*'"
    r'|\d[\w\']*|[a-zA-Z_]\w*|::|->|[^\s]',
    re.DOTALL,
)
LOOKUP_NAMES = re.compile(r"\b(?:tr|tr_count|localization|server_text|NpcTalk|send_notice|send_counted_notice)\b")
CPP_IDENTIFIER = re.compile(r"[a-zA-Z_]\w*")
EXPRESSION_KEYWORDS = {"return", "co_return", "co_yield", "throw"}
CLIENT_LOOKUPS = {"text": ("",), "format": ("",), "count": COUNT_SUFFIXES}
SERVER_LOOKUPS = {"text": ("",), "format": ("",), "format_count": COUNT_SUFFIXES}
NOTICE_LOOKUPS = {"send_notice": ("",), "send_counted_notice": COUNT_SUFFIXES}

# Positions are zero-based text arguments. Only use unqualified names with a
# distinct meaning in the client. The other sinks require their qualifier.
CLIENT_TEXT_SINKS = {
    "add_damage_text": (1,),
    "add_event_list": (0,),
    "add_hint_line": (0,),
    "clipped_text": (1,),
    "draw_aligned": (3,),
    "draw_centered_notice_frame": (2,),
    "draw_kit_notice_frame": (3,),
    "draw_left": (2, 3),
    "draw_mouse_hint": (0,),
    "draw_notice_frame": (2,),
    "draw_stat_value": (4,),
    "note_row": (3,),
    "put_aligned_lines": (3,),
    "put_aligned_string": (3,),
    "put_aligned_string_up": (3,),
    "put_crusade_status": (3,),
    "put_left_string": (3,),
    "put_left_wrapped_string": (2,),
    "put_string": (2,),
    "put_string_keep_tail": (2, 3),
    "put_string_spr_font": (2,),
    "put_string_up": (2,),
    "put_wrapped_string": (3,),
    "text_recolored": (1,),
}
SHARED_TEXT_SINKS = {
    "draw_pixel_text_centred": (4,),
    "draw_text": (3,),
    "draw_text_aligned": (),  # Rectangle and coordinate overloads.
    "draw_text_wrapped": (5,),
}
SINK_NAMES = re.compile(r"\b(?:"
                        + "|".join((*CLIENT_TEXT_SINKS, *SHARED_TEXT_SINKS,
                                    "show_error", "send_notify_msg", "dialog_text"))
                        + r")\b")
GROUP_CLOSERS = {"(": ")", "[": "]", "{": "}"}


def unique_json_fields(pairs):
    fields = {}
    for name, value in pairs:
        if name in fields:
            raise ValueError(f"duplicate JSON field {name!r}")
        fields[name] = value
    return fields


def client_rows(path, errors):
    with (ROOT / path).open(encoding="utf-8", newline="\n") as catalog:
        yield from jsonl_rows(path, catalog, 1, errors)


def jsonl_rows(path, lines, first_line, errors):
    for line_number, line in enumerate(lines, start=first_line):
        line = line.removesuffix("\n").removesuffix("\r")
        if not line:
            continue
        location = f"{path}:{line_number}"
        try:
            row = json.loads(line, object_pairs_hook=unique_json_fields)
            if not isinstance(row, dict):
                raise ValueError("expected a JSON object")
            yield location, row.get("key"), row.get("enUS")
        except ValueError as error:
            errors.append(f"{location}: {error}")


def server_rows(path, errors):
    # The seed sidecar uses SQL expressions such as char(10) for newlines.
    # Leave these columns untyped so Python can reject non-text data as written.
    with closing(sqlite3.connect(":memory:")) as database:
        database.execute('CREATE TABLE localization ("key", "enUS")')
        # The catalog only needs inserts into the single in-memory table.
        allowed = {sqlite3.SQLITE_INSERT, sqlite3.SQLITE_SELECT, sqlite3.SQLITE_READ,
                   sqlite3.SQLITE_FUNCTION, sqlite3.SQLITE_TRANSACTION}
        database.set_authorizer(lambda action, *_: sqlite3.SQLITE_OK if action in allowed else sqlite3.SQLITE_DENY)
        try:
            database.executescript((ROOT / path).read_text(encoding="utf-8"))
            for key, words in database.execute('SELECT "key", "enUS" FROM localization'):
                yield str(path), key, words
        except sqlite3.Error as error:
            errors.append(f"{path}: {error}")


def load_catalog(path, read_rows, errors):
    entries = {}
    for location, key, words in read_rows(path, errors):
        if not isinstance(key, str) or not DOTTED_KEY.fullmatch(key):
            errors.append(f"{location}: invalid dotted localization key {key!r}")
            continue
        if key in entries:
            errors.append(f"{location}: duplicate localization key {key!r}")
        if not isinstance(words, str) or not words.strip() or "\0" in words:
            errors.append(f"{location}: expected nonempty enUS text for {key!r}")
        entries[key] = words
    if not entries:
        errors.append(f"{path}: no localization entries")
    return entries


def string_value(token):
    if token.lastgroup == "raw":
        return token["body"]
    if token.lastgroup == "string":
        return token[0][token[0].index('"') + 1:-1]
    return None


def literal_argument(tokens, values, index, end=None):
    parts = []
    limit = len(tokens) if end is None else end
    while index < limit:
        part = string_value(tokens[index])
        if part is None:
            break
        parts.append(part)
        index += 1
        if (index < limit and values[index] == "sv"
                and tokens[index - 1].end() == tokens[index].start()):
            index += 1
    terminated = index == end if end is not None else values[index:index + 1] in ([","], [")"])
    if parts and terminated:
        return "".join(parts)
    return None


def group_end(values, start, opening, closing):
    depth = 0
    for index in range(start, len(values)):
        if values[index] == opening:
            depth += 1
        elif values[index] == closing:
            depth -= 1
            if depth == 0:
                return index
    raise ValueError(f"unterminated {opening}{closing} group")


def in_hb_namespace(values, index, subsystem):
    qualifiers = []
    while index >= 2 and values[index - 1] == "::":
        qualifier = values[index - 2]
        if not CPP_IDENTIFIER.fullmatch(qualifier) or qualifier in EXPRESSION_KEYWORDS:
            break
        qualifiers.append(qualifier)
        index -= 2
    if index > 0:
        if values[index - 1] in (".", "->"):
            return False
        if values[index - 1] == "::":
            return qualifiers == [subsystem, "hb"]
    return qualifiers in ([], [subsystem], [subsystem, "hb"])


def direct_lookups(path, tokens, values):
    server_names = {"server_text"}
    for index, value in enumerate(values):
        if value == "namespace" and values[index + 2:index + 3] == ["="]:
            alias_tokens = values[index + 3:index + 10]
            if alias_tokens[:1] == ["::"]:
                alias_tokens = alias_tokens[1:]
            if alias_tokens[:6] == ["hb", "::", "client", "::", "server_text", ";"]:
                server_names.add(values[index + 1])

    for index, name in enumerate(values):
        if values[index + 1:index + 2] != ["("]:
            continue
        if name in ("tr", "tr_count") and in_hb_namespace(values, index, "client"):
            catalog = CLIENT_CATALOG
            suffixes = COUNT_SUFFIXES if name == "tr_count" else ("",)
        elif (name in CLIENT_LOOKUPS and index >= 6
              and values[index - 6:index] == ["localization", "::", "get", "(", ")", "."]
              and in_hb_namespace(values, index - 6, "client")):
            catalog = CLIENT_CATALOG
            suffixes = CLIENT_LOOKUPS[name]
        elif (name in SERVER_LOOKUPS and index > 1 and values[index - 1] == "::"
              and values[index - 2] in server_names and in_hb_namespace(values, index - 2, "client")):
            catalog = SERVER_CATALOG
            suffixes = SERVER_LOOKUPS[name]
        elif name == "send_notice_packet" and path == NOTICE_SENDER:
            arguments, _ = group_arguments(values, index + 1)
            if len(arguments) < 5:
                continue
            for token, key in static_key_choices(tokens, values, *arguments[2]):
                count_start, count_end = arguments[4]
                count = values[count_start:count_end]
                if count == ["std", "::", "nullopt"]:
                    suffixes = ("",)
                elif count[:2] == ["notice_value", "{"]:
                    suffixes = COUNT_SUFFIXES
                else:
                    raise ValueError(f"expected an explicit count or std::nullopt for {key!r}")
                yield SERVER_CATALOG, token, key, suffixes
            continue
        elif (name in NOTICE_LOOKUPS and path.parts[1] == "server" and index >= 2
              and values[index - 2:index] == ["notify_sender", "::"]
              and in_hb_namespace(values, index - 2, "server")):
            arguments, _ = group_arguments(values, index + 1)
            if len(arguments) >= 3:
                for token, key in static_key_choices(tokens, values, *arguments[2]):
                    yield SERVER_CATALOG, token, key, NOTICE_LOOKUPS[name]
            continue
        else:
            continue
        argument = index + 2
        key = literal_argument(tokens, values, argument)
        if key is not None:
            yield catalog, tokens[argument], key, suffixes


def baked_button_lookups(tokens, values):
    namespace = ["namespace", "hb", "::", "client", "::", "baked_text", "{"]
    declaration = ["baked_buttons", "=", "[", "]", "{"]
    initializer = ["constexpr", "entry", "list", "[", "]", "=", "{"]
    for index, value in enumerate(values):
        if value == "namespace" and values[index:index + len(namespace)] == namespace:
            namespace_start = index + len(namespace) - 1
            break
    else:
        raise ValueError("could not find the baked text namespace")

    namespace_end = group_end(values, namespace_start, "{", "}")
    for index in range(namespace_start + 1, namespace_end):
        if values[index:index + len(declaration)] == declaration:
            table_start = index + len(declaration) - 1
            break
    else:
        raise ValueError("could not find the baked_buttons declaration")

    table_end = group_end(values, table_start, "{", "}")
    for index in range(table_start + 1, table_end):
        if values[index:index + len(initializer)] == initializer:
            rows, _ = group_arguments(values, index + len(initializer) - 1)
            break
    else:
        raise ValueError("could not find the baked_buttons entry list")

    for start, end in rows:
        if start == end:  # Trailing comma.
            continue
        if values[start] != "{":
            raise ValueError("expected a braced baked_buttons row")
        fields, closing = group_arguments(values, start)
        if closing != end - 1 or len(fields) != 2:
            raise ValueError("expected a frame and button in each baked_buttons row")
        button_start, button_end = fields[1]
        if button_start == button_end or values[button_start] != "{":
            raise ValueError("expected a braced baked_buttons button")
        button_fields, closing = group_arguments(values, button_start)
        if closing != button_end - 1 or len(button_fields) != 2:
            raise ValueError("expected a label key and hover state in each baked_buttons button")
        key_start, key_end = button_fields[0]
        key = literal_argument(tokens, values, key_start, key_end)
        if key is None:
            raise ValueError("expected a literal label key in each baked_buttons button")
        yield CLIENT_CATALOG, tokens[key_start], key, ("",)


def tester_affix_lookups(tokens, values):
    """Check string arguments in Tester option rows whose keys are resolved later."""
    for index, value in enumerate(values):
        if value not in ("m_valid_prefixes", "m_valid_secondaries"):
            continue
        if values[index + 1:index + 5] != [".", "push_back", "(", "{"]:
            continue
        fields, _ = group_arguments(values, index + 4)
        if len(fields) != 3:
            raise ValueError("expected an ID, key and multiplier in a Tester affix option")
        id_start, id_end = fields[0]
        if id_end != id_start + 1 or not values[id_start].isdecimal():
            raise ValueError("expected a numeric ID in a Tester affix option")
        key_start, key_end = fields[1]
        if values[id_start] == "0" and values[key_start:key_end] == ["{", "}"]:
            continue  # The Tester uses its local None label for the zero option.
        key = literal_argument(tokens, values, key_start, key_end)
        family = "prefix" if value == "m_valid_prefixes" else "secondary"
        namespace = f"affix.{family}_{values[id_start]}."
        if key is None or not key.startswith(namespace):
            raise ValueError(f"expected a Tester affix key in {namespace!r}")
        yield SERVER_CATALOG, tokens[key_start], key, ("",)


def named_lookups(path, tokens, values):
    for name in KEY_TABLES.get(path, ()):
        for index, value in enumerate(values):
            if value == name and values[index + 1:index + 2] in (["{"], ["="]):
                start = index + 1
                break
        else:
            raise ValueError(f"could not find the localization declaration {name!r}")
        if values[start] == "=":
            start += 1
        end = group_end(values, start, "{", "}") if values[start] == "{" else values.index(";", start)
        catalog = SERVER_CATALOG if path.parts[1] == "server" else CLIENT_CATALOG
        for token in tokens[start:end]:
            key = string_value(token)
            if key is not None:
                yield catalog, token, key, ("",)

    if path == TESTER_AFFIXES:
        yield from tester_affix_lookups(tokens, values)

    if path == BAKED_BUTTONS:
        yield from baked_button_lookups(tokens, values)

    if path == LOGIN_RESULTS:
        for name, suffixes in (("message_key", (".body", ".title")), ("reason_key", ("",))):
            start = values.index("{", values.index(name))
            end = group_end(values, start, "{", "}")
            for index in range(start + 1, end):
                if values[index - 1] == "return" and string_value(tokens[index]) is not None:
                    yield CLIENT_CATALOG, tokens[index], string_value(tokens[index]), suffixes

    if path in KEY_ARRAY_ROWS:
        name, field_count, key_field, catalog = KEY_ARRAY_ROWS[path]
        for index, value in enumerate(values):
            if value == name and values[index + 1:index + 5] == ["[", "]", "=", "{"]:
                rows, _ = group_arguments(values, index + 4)
                break
        else:
            raise ValueError(f"could not find the localization declaration {name!r}")
        for start, end in rows:
            if start == end:  # Trailing comma.
                continue
            if values[start] != "{":
                raise ValueError(f"expected a braced {name} row")
            fields, closing = group_arguments(values, start)
            if closing != end - 1 or len(fields) != field_count:
                raise ValueError(f"expected {field_count} fields in a {name} row")
            key_start, key_end = fields[key_field]
            key = literal_argument(tokens, values, key_start, key_end)
            if key is None:
                raise ValueError(f"expected a literal localization key in a {name} row")
            yield catalog, tokens[key_start], key, ("",)

    if path == EVENT_COMMAND:
        # start_crusade sends a local key selected by the reason it could not start.
        declaration = ["const", "std", "::", "string_view", "key", "="]
        for index, value in enumerate(values):
            if value == "const" and values[index:index + len(declaration)] == declaration:
                start = index + len(declaration)
                keys = list(static_key_choices(tokens, values, start, values.index(";", start)))
                if not keys:
                    raise ValueError("expected static localization choices in the Crusade refusal key")
                for token, key in keys:
                    yield SERVER_CATALOG, token, key, ("",)
                break
        else:
            raise ValueError("could not find the Crusade refusal key declaration")

    # These explicitly opened NPC dialogs take a server-catalog key in argument five.
    for index in range(len(values)):
        if values[index:index + 5] != ["enable_dialog_box", "(", "DialogBoxId", "::", "NpcTalk"]:
            continue
        end = group_end(values, index + 1, "(", ")")
        argument = index + 5
        commas = 0
        while argument < end and commas < 4:
            token = values[argument]
            if token == ",":
                commas += 1
            elif token in ("(", "{", "["):
                argument = group_end(values, argument, token, {"(": ")", "{": "}", "[": "]"}[token])
            argument += 1
        key = literal_argument(tokens, values, argument)
        if key is not None:
            yield SERVER_CATALOG, tokens[argument], key, ("",)


def group_arguments(values, opening):
    """Return half-open ranges for top-level comma-separated fields."""
    closer = GROUP_CLOSERS[values[opening]]
    arguments = []
    start = index = opening + 1
    while index < len(values):
        token = values[index]
        if token == closer:
            if index != start or arguments:
                arguments.append((start, index))
            return arguments, index
        if token == ",":
            arguments.append((start, index))
            start = index + 1
        elif token in GROUP_CLOSERS:
            index = group_end(values, index, token, GROUP_CLOSERS[token])
        index += 1
    raise ValueError(f"unterminated {values[opening]}{closer} argument group")


def static_key_choices(tokens, values, start, end):
    """Read a literal key or the literal alternatives of a conditional expression."""
    while start < end and values[start] == "(" and group_end(values, start, "(", ")") == end - 1:
        start += 1
        end -= 1
    key = literal_argument(tokens, values, start, end)
    if key is not None:
        yield tokens[start], key
        return
    condition = None
    pending = 0
    index = start
    while index < end:
        value = values[index]
        if value in GROUP_CLOSERS:
            index = group_end(values, index, value, GROUP_CLOSERS[value])
        elif value == "?":
            if condition is None:
                condition = index
            pending += 1
        elif value == ":" and pending:
            pending -= 1
            if pending == 0:
                yield from static_key_choices(tokens, values, condition + 1, index)
                yield from static_key_choices(tokens, values, index + 1, end)
                return
        index += 1


def text_sink(path, values, index):
    """Classify the call before inspecting its arguments."""
    name = values[index]
    qualifier = values[index - 2:index] if index >= 2 else []
    if path.parts[1] == "server":
        if name == "send_notify_msg":
            return "send_notify_msg/NoticeMsg", (6,)
    elif path.parts[1] == "client":
        if name in CLIENT_TEXT_SINKS:
            return name, CLIENT_TEXT_SINKS[name]
        if name in SHARED_TEXT_SINKS and values[index - 4:index] == ["shared", "::", "text", "::"]:
            return f"shared::text::{name}", SHARED_TEXT_SINKS[name]
        if name == "draw" and qualifier == ["dialog_text", "::"]:
            return "dialog_text::draw", (2,)
        if name == "show_error" and qualifier == ["Window", "::"]:
            return "Window::show_error", (0, 1)
    return None


def inline_text(tokens, values, start, end):
    """Read literal text, including its standard string or inline format wrappers."""
    if end - start > 4 and values[end - 4:end] in ([".", "c_str", "(", ")"], [".", "data", "(", ")"]):
        end -= 4
    if start >= end:
        return None
    parts = []
    first = start
    while start < end:
        part = string_value(tokens[start])
        if part is None:
            break
        parts.append(part)
        start += 1
        if (start < end and values[start] in ("s", "sv")
                and tokens[start - 1].end() == tokens[start].start()):
            start += 1
    if parts and start == end:
        return tokens[first], "".join(parts)

    start = first
    if (values[start:start + 1] == ["("]
            and group_end(values, start, "(", ")") == end - 1):
        return inline_text(tokens, values, start + 1, end - 1)
    elif values[start:start + 2] == ["std", "::"] and start + 3 < end:
        wrapper = values[start + 2]
        opening = values[start + 3]
        if (wrapper in ("string", "string_view") and opening in ("(", "{")
                and group_end(values, start + 3, opening, GROUP_CLOSERS[opening]) == end - 1):
            return inline_text(tokens, values, start + 4, end - 1)
        if wrapper == "format" and opening == "(":
            args, closing = group_arguments(values, start + 3)
            if closing == end - 1 and args:
                return inline_text(tokens, values, *args[0])
    return None


def named_text_arguments(path, values):
    """Find text expressions in the specific caption producers that assign before drawing."""
    if path == FLOATING_TEXT:
        function = values.index("add_damage_from_value")
        opening = values.index("{", function)
        end = group_end(values, opening, "{", "}")
        # This routine passes its local txt to add_damage_text in each damage branch.
        for index in range(opening + 1, end):
            if values[index:index + 2] == ["txt", "="] and values[index + 2] != "=":
                yield "add_damage_text", 1, (index + 2, values.index(";", index + 2, end))
    elif path == SPLASH_SCREEN:
        for index in range(len(values)):
            if values[index:index + 4] == ["m_credits", "=", "{", "{"]:
                rows, _ = group_arguments(values, index + 3)
                break
        else:
            raise ValueError("could not find the splash credit initializer")
        for start, end in rows:
            if start == end:
                continue  # Trailing comma.
            if values[start] != "{":
                raise ValueError("expected a braced splash credit row")
            fields, closing = group_arguments(values, start)
            if closing != end - 1 or len(fields) != 2:
                raise ValueError("expected text and link fields in a splash credit row")
            yield "m_credits", 0, fields[0]


def sink_arguments(path, values):
    yield from named_text_arguments(path, values)
    for index, name in enumerate(values):
        if values[index + 1:index + 2] != ["("]:
            continue
        match = text_sink(path, values, index)
        if match is None:
            continue
        sink, positions = match
        arguments, _ = group_arguments(values, index + 1)
        if name == "send_notify_msg":
            if len(arguments) < 7:
                continue
            start, end = arguments[2]
            if values[start:end][-3:] != ["Notify", "::", "NoticeMsg"]:
                continue
        elif name == "draw_text_aligned":
            positions = {4: (2,), 5: (2,), 6: (5,), 7: (5,)}.get(len(arguments), ())
        for position in positions:
            if position < len(arguments):
                yield sink, position, arguments[position]


def source_literals(path, tokens, values):
    for sink, position, argument in sink_arguments(path, values):
        literal = inline_text(tokens, values, *argument)
        if literal is not None:
            token, words = literal
            if words.strip():
                yield token, (path.as_posix(), sink, position + 1, words)


def check_bootstrap(source, tokens, values, errors):
    """Validate the independent startup catalog and its lookup references."""
    declaration = values.index("bootstrap_jsonl")
    token = tokens[declaration + 2]
    if values[declaration + 1] != "=" or token.lastgroup != "raw" or values[declaration + 3] != ";":
        raise ValueError("expected a raw JSONL bootstrap_jsonl initializer")
    first_line = source.count("\n", 0, token.start()) + 1

    def rows(path, errors):
        return jsonl_rows(path, token["body"].split("\n"), first_line, errors)

    catalog = load_catalog(BOOTSTRAP, rows, errors)
    for index in range(len(values)):
        if values[index:index + 4] != ["bootstrap", ".", "text", "("]:
            continue
        start = index + 4
        line = source.count("\n", 0, tokens[index].start()) + 1
        key = literal_argument(tokens, values, start)
        check_lookup(f"{BOOTSTRAP}:{line}", BOOTSTRAP, key, ("",), {BOOTSTRAP: catalog}, errors)


def source_checks(catalogs, errors):
    baseline = load_literal_baseline(errors)
    seen = Counter()
    for folder in ("sources/client", "sources/server", "sources/dependencies/shared"):
        for filename in sorted((ROOT / folder).rglob("*")):
            if filename.suffix not in (".cpp", ".cc", ".cxx", ".h", ".hpp", ".inl"):
                continue
            path = filename.relative_to(ROOT)
            # Some older source comments contain Windows-1252 bytes. Keep them
            # opaque to the scanner, while requiring UTF-8 in both catalogs.
            source = filename.read_text(encoding="utf-8", errors="surrogateescape")
            has_lookups = (LOOKUP_NAMES.search(source) or path in KEY_TABLES or path in KEY_ARRAY_ROWS
                           or path in (LOGIN_RESULTS, BAKED_BUTTONS, TESTER_AFFIXES))
            has_sinks = path in (FLOATING_TEXT, SPLASH_SCREEN) or (
                path.parts[1] in ("client", "server") and SINK_NAMES.search(source))
            if not has_lookups and not has_sinks and path != BOOTSTRAP:
                continue
            tokens = [token for token in CPP_TOKEN.finditer(source) if token.lastgroup != "comment"]
            values = [token[0] for token in tokens]
            try:
                if path == BOOTSTRAP:
                    check_bootstrap(source, tokens, values, errors)
                if has_lookups:
                    for lookups in (direct_lookups(path, tokens, values), named_lookups(path, tokens, values)):
                        for catalog, token, key, suffixes in lookups:
                            line = source.count("\n", 0, token.start()) + 1
                            check_lookup(f"{path}:{line}", catalog, key, suffixes, catalogs, errors)
                if has_sinks:
                    for token, fingerprint in source_literals(path, tokens, values):
                        seen[fingerprint] += 1
                        if seen[fingerprint] > baseline[fingerprint]:
                            _, sink, argument, words = fingerprint
                            line = source.count("\n", 0, token.start()) + 1
                            errors.append(f"{path}:{line}: localize {sink} argument {argument} {words!r}")
            except ValueError as error:
                errors.append(f"{path}: {error}")
    for fingerprint, count in (baseline - seen).items():
        path, sink, argument, words = fingerprint
        remaining = baseline[fingerprint] - count
        errors.append(f"{LITERAL_BASELINE}: {path}: reduce {sink} argument {argument} "
                      f"{words!r} to {remaining} occurrences (remove entry if zero)")


def load_literal_baseline(errors):
    baseline = Counter()
    with (ROOT / LITERAL_BASELINE).open(encoding="utf-8") as source:
        for line_number, line in enumerate(source, start=1):
            try:
                path, sink, argument, words, count = json.loads(line)
                fingerprint = path, sink, argument, words
                if (not isinstance(path, str) or not isinstance(sink, str) or not isinstance(words, str)
                        or type(argument) is not int or argument < 1 or type(count) is not int or count < 1):
                    raise ValueError("expected [path, sink, argument, text, positive count]")
                if fingerprint in baseline:
                    raise ValueError("duplicate baseline entry")
                baseline[fingerprint] = count
            except (TypeError, ValueError) as error:
                errors.append(f"{LITERAL_BASELINE}:{line_number}: {error}")
    return baseline


def screen_lookups(path):
    with (ROOT / path).open(encoding="utf-8") as config:
        screens = json.load(config)["screens"]
    for name, screen in screens.items():
        for index, layer in enumerate(screen["layers"], start=1):
            if layer.get("draw") == "text":
                yield f"{path} ({name}, layer {index})", CLIENT_CATALOG, layer.get("key"), ("",)


def check_map_titles(catalogs, errors):
    # The world seed sidecar has one INSERT per map. Map titles are looked up by
    # an ASCII-lowercased gameplay ID and must also exist for inactive maps.
    required = set()
    inventory = (ROOT / MAP_INVENTORY).read_text(encoding="utf-8")
    for line_number, line in enumerate(inventory.splitlines(), start=1):
        if not line:
            continue
        location = f"{MAP_INVENTORY}:{line_number}"
        row = MAP_ROW.match(line)
        if row is None:
            errors.append(f"{location}: expected a maps INSERT with a canonical map ID")
            continue
        key = f"map.{row[1].lower()}.name"
        if key in required:
            errors.append(f"{location}: map ID resolves to duplicate title key {key!r}")
        required.add(key)

    if not required:
        errors.append(f"{MAP_INVENTORY}: no canonical map IDs")
        return

    def title_keys(catalog):
        return {key for key in catalogs[catalog] if key.startswith("map.") and key.endswith(".name")}

    server_keys = title_keys(SERVER_CATALOG)
    for key in sorted(required - server_keys):
        errors.append(f"{SERVER_CATALOG}: missing map title key {key!r}")
    for key in sorted(server_keys - required):
        errors.append(f"{SERVER_CATALOG}: map title key {key!r} has no canonical map ID")
    for key in sorted(title_keys(CLIENT_CATALOG)):
        errors.append(f"{CLIENT_CATALOG}: map title key {key!r} belongs in {SERVER_CATALOG}")


def check_config_names(catalogs, errors):
    # Config rows can share a name key, such as the inactive skill placeholders.
    for kind in ("item", "magic", "skill", "npc"):
        table = "items" if kind == "item" else f"{kind}_configs"
        path = SERVER_CATALOG.with_name(f"{table}.data.sql")
        row_pattern = re.compile(
            rf"""INSERT INTO "{table}" \("{kind}_id", "unique_name", [^)]+\) VALUES \((\d+), '([^']*)', .+\);"""
        )
        required = set()
        seen_ids = set()
        for line_number, line in enumerate((ROOT / path).read_text(encoding="utf-8").splitlines(), start=1):
            if not line.strip():
                continue
            location = f"{path}:{line_number}"
            row = row_pattern.fullmatch(line)
            if row is None:
                errors.append(f"{location}: expected a {kind} INSERT with a unique_name")
                continue
            config_id, unique_name = int(row[1]), row[2]
            if kind == "item" and not 0 < config_id < 5000:
                errors.append(f"{location}: item ID {config_id} is outside the config range")
                continue
            if config_id in seen_ids:
                errors.append(f"{location}: duplicate {kind} ID {config_id}")
            seen_ids.add(config_id)
            key = f"{kind}.{unique_name}.name"
            if not UNIQUE_NAME.fullmatch(unique_name) or len(key) > 96:
                errors.append(f"{location}: invalid {kind} unique name {unique_name!r}")
                continue
            required.add(key)
            if key not in catalogs[SERVER_CATALOG]:
                errors.append(f"{location}: missing {kind} name key {key!r} in {SERVER_CATALOG}")

        if not required:
            errors.append(f"{path}: no {kind} name keys")
            continue

        def name_keys(catalog):
            return {key for key in catalogs[catalog] if key.startswith(f"{kind}.") and key.endswith(".name")}

        for key in sorted(name_keys(SERVER_CATALOG) - required):
            errors.append(f"{SERVER_CATALOG}: {kind} name key {key!r} has no config row")
        for key in sorted(name_keys(CLIENT_CATALOG)):
            errors.append(f"{CLIENT_CATALOG}: {kind} name key {key!r} belongs in {SERVER_CATALOG}")


def affix_enum_values(source, name):
    """Read explicit protocol IDs from the shared affix enum."""
    declaration = re.search(rf"enum class {name}\s*:\s*uint8_t\s*\{{([^}}]+)\}};", source)
    if declaration is None:
        raise ValueError(f"{AFFIX_ENUMS}: missing affix enum {name}")
    body = re.sub(r"//[^\n]*", "", declaration[1])
    members = {}
    for declaration_line in body.split(","):
        if not declaration_line.strip():
            continue
        entry = re.fullmatch(r"\s*(\w+)\s*=\s*(\d+)\s*", declaration_line)
        if entry is None:
            raise ValueError(f"{AFFIX_ENUMS}: expected an explicit numeric ID in {name}")
        members[entry[1]] = int(entry[2])
    return members


def check_affix_catalog(catalogs, errors):
    source = (ROOT / AFFIX_ENUMS).read_text(encoding="utf-8")
    try:
        prefix = affix_enum_values(source, "AttributePrefixType")
        secondary = affix_enum_values(source, "SecondaryEffectType")
        visible_prefixes = set(prefix.values()) - {prefix["None"], prefix["Reserved4"]}
        labeled_prefixes = visible_prefixes - {prefix["Righteous"]}
        inline_prefixes = {prefix[name] for name in ("Light", "Sharp", "Ancient", "ManaConverting")}
        value_prefixes = labeled_prefixes - inline_prefixes - {prefix["Agile"]}
        tester_prefixes = {prefix[name] for name in ("ManaConverting", "CritChance")}
        secondaries = set(secondary.values()) - {secondary["None"]}
    except (ValueError, KeyError) as error:
        errors.append(f"{AFFIX_ENUMS}: could not read affix IDs ({error})")
        return

    required = {}
    for family, role, ids, formatted in (
        ("prefix", "name", visible_prefixes, False),
        ("prefix", "effect_label", labeled_prefixes - inline_prefixes, False),
        ("prefix", "effect_label", inline_prefixes, True),
        ("prefix", "effect_value", value_prefixes, True),
        ("prefix", "tester_label", tester_prefixes, False),
        ("secondary", "effect_label", secondaries, False),
        ("secondary", "effect_value", secondaries, True),
        ("secondary", "tester_label", secondaries, False),
    ):
        for affix_id in ids:
            required[f"affix.{family}_{affix_id}.{role}"] = ["value"] if formatted else []

    server = {key: words for key, words in catalogs[SERVER_CATALOG].items() if key.startswith("affix.")}
    for key in sorted(required.keys() - server.keys()):
        errors.append(f"{SERVER_CATALOG}: missing affix key {key!r}")
    for key in sorted(server.keys() - required.keys()):
        errors.append(f"{SERVER_CATALOG}: unexpected affix key {key!r}")
    for key in sorted(required.keys() & server.keys()):
        pattern = server[key]
        if not isinstance(pattern, str):
            continue  # The catalog reader reports invalid values.
        names = [name for name in re.findall(r"\{\{|\}\}|\{([^{}]+)\}", pattern) if name]
        if names != required[key]:
            errors.append(f"{SERVER_CATALOG}: unexpected placeholders for {key!r}: {names!r}"
                          f" (expected {required[key]!r})")
    for key in sorted(catalogs[CLIENT_CATALOG]):
        if key.startswith("affix."):
            errors.append(f"{CLIENT_CATALOG}: affix key {key!r} belongs in {SERVER_CATALOG}")


def check_lookup(location, catalog, key, suffixes, catalogs, errors):
    if not isinstance(key, str) or not DOTTED_KEY.fullmatch(key):
        errors.append(f"{location}: invalid dotted localization key {key!r}")
        return
    for suffix in suffixes:
        entry = key + suffix
        if entry not in catalogs[catalog]:
            errors.append(f"{location}: missing localization key {entry!r} in {catalog}")


def main():
    errors = []
    screen_config = CLIENT_DATA / "config/screens.json"
    try:
        catalogs = {
            CLIENT_CATALOG: load_catalog(CLIENT_CATALOG, client_rows, errors),
            SERVER_CATALOG: load_catalog(SERVER_CATALOG, server_rows, errors),
        }
        for key in sorted(catalogs[CLIENT_CATALOG].keys() & catalogs[SERVER_CATALOG].keys()):
            errors.append(f"{CLIENT_CATALOG}: key {key!r} also exists in {SERVER_CATALOG}")
        check_map_titles(catalogs, errors)
        check_config_names(catalogs, errors)
        check_affix_catalog(catalogs, errors)
        source_checks(catalogs, errors)
        try:
            for lookup in screen_lookups(screen_config):
                check_lookup(*lookup, catalogs, errors)
        except (ValueError, KeyError, TypeError, AttributeError) as error:
            errors.append(f"{screen_config}: {error}")
    except (OSError, UnicodeError) as error:
        errors.append(str(error))

    if errors:
        for error in errors:
            message = error.encode("ascii", errors="backslashreplace").decode("ascii")
            print(f"Localization error: {message}", file=sys.stderr)
        return 1
    print("Localization catalogs, key references and text sinks verified.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
