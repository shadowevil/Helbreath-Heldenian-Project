"""Validate enUS catalogs, referenced keys and literal text at named UI/notice sinks.

The scanner reads source before preprocessing and treats server_text namespace aliases
as file-wide. It does not resolve variables, macros, aliases to renderers or arbitrary
C++ expressions. Keep reviewing those paths for unlocalized text.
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
# Each row records [path, sink, 1-based argument, literal text, count].
# Remove rows or reduce counts when these existing literals are localized.
LITERAL_BASELINE = Path("sources/build_tools/localization_literal_baseline.jsonl")
DOTTED_KEY = re.compile(r"[a-z0-9_]+(?:\.[a-z0-9_]+)+")

# Literal-bearing declarations used by consumers that pass a variable to a lookup.
# Each initializer contains keys only, along with its non-string fields.
KEY_TABLES = {
    Path("sources/client/dialog_text_content.cpp"): (
        "crusade_dialog_keys", "help_dialog_keys", "game_message_keys",
    ),
    Path("sources/client/screen_login.cpp"): ("labels", "help_key"),
    Path("sources/client/screen_main_menu.cpp"): ("items",),
    Path("sources/server/notify_sender.cpp"): ("npc_talk_keys",),
}
LOGIN_RESULTS = Path("sources/client/overlay_log_res_msg.cpp")
TALL_TITLES = Path("sources/client/dialog_box.cpp")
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
LOOKUP_NAMES = re.compile(r"\b(?:tr|tr_count|localization|server_text|NpcTalk)\b")
CPP_IDENTIFIER = re.compile(r"[a-zA-Z_]\w*")
EXPRESSION_KEYWORDS = {"return", "co_return", "co_yield", "throw"}
CLIENT_LOOKUPS = {"text": ("",), "format": ("",), "count": COUNT_SUFFIXES}
SERVER_LOOKUPS = {"text": ("",), "format": ("",), "format_count": COUNT_SUFFIXES}

# Positions are zero-based text arguments. Only use unqualified names with a
# distinct meaning in the client. The other sinks require their qualifier.
CLIENT_TEXT_SINKS = {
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
        for line_number, line in enumerate(catalog, start=1):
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
    entries = set()
    for location, key, words in read_rows(path, errors):
        if not isinstance(key, str) or not DOTTED_KEY.fullmatch(key):
            errors.append(f"{location}: invalid dotted localization key {key!r}")
            continue
        if key in entries:
            errors.append(f"{location}: duplicate localization key {key!r}")
        if not isinstance(words, str) or not words.strip() or "\0" in words:
            errors.append(f"{location}: expected nonempty enUS text for {key!r}")
        entries.add(key)
    if not entries:
        errors.append(f"{path}: no localization entries")
    return entries


def string_value(token):
    if token.lastgroup == "raw":
        return token["body"]
    if token.lastgroup == "string":
        return token[0][token[0].index('"') + 1:-1]
    return None


def literal_argument(tokens, values, index):
    parts = []
    while index < len(tokens):
        part = string_value(tokens[index])
        if part is None:
            break
        parts.append(part)
        index += 1
        if (values[index:index + 1] == ["sv"]
                and tokens[index - 1].end() == tokens[index].start()):
            index += 1
    if parts and values[index:index + 1] in ([","], [")"]):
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


def in_client_namespace(values, index):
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
            return qualifiers == ["client", "hb"]
    return qualifiers in ([], ["client"], ["client", "hb"])


def direct_lookups(tokens, values):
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
        if name in ("tr", "tr_count") and in_client_namespace(values, index):
            catalog = CLIENT_CATALOG
            suffixes = COUNT_SUFFIXES if name == "tr_count" else ("",)
        elif (name in CLIENT_LOOKUPS and index >= 6
              and values[index - 6:index] == ["localization", "::", "get", "(", ")", "."]
              and in_client_namespace(values, index - 6)):
            catalog = CLIENT_CATALOG
            suffixes = CLIENT_LOOKUPS[name]
        elif (name in SERVER_LOOKUPS and index > 1 and values[index - 1] == "::"
              and values[index - 2] in server_names and in_client_namespace(values, index - 2)):
            catalog = SERVER_CATALOG
            suffixes = SERVER_LOOKUPS[name]
        else:
            continue
        argument = index + 2
        key = literal_argument(tokens, values, argument)
        if key is not None:
            yield catalog, tokens[argument], key, suffixes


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

    if path == LOGIN_RESULTS:
        for name, suffixes in (("message_key", (".body", ".title")), ("reason_key", ("",))):
            start = values.index("{", values.index(name))
            end = group_end(values, start, "{", "}")
            for index in range(start + 1, end):
                if values[index - 1] == "return" and string_value(tokens[index]) is not None:
                    yield CLIENT_CATALOG, tokens[index], string_value(tokens[index]), suffixes

    if path == TALL_TITLES:
        for index, value in enumerate(values):
            if value == "tall_titles" and values[index + 1:index + 5] == ["[", "]", "=", "{"]:
                rows, _ = group_arguments(values, index + 4)
                break
        else:
            raise ValueError("could not find the localization declaration 'tall_titles'")
        for start, end in rows:
            if start == end:  # Trailing comma.
                continue
            if values[start] != "{":
                raise ValueError("expected a braced tall_titles row")
            fields, closing = group_arguments(values, start)
            if closing != end - 1 or len(fields) != 3:
                raise ValueError("expected three fields in a tall_titles row")
            key_start, _ = fields[1]
            key = literal_argument(tokens, values, key_start)
            if key is None:
                raise ValueError("expected a literal localization key in a tall_titles row")
            yield CLIENT_CATALOG, tokens[key_start], key, ("",)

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


def source_literals(path, tokens, values):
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
            if position >= len(arguments):
                continue
            literal = inline_text(tokens, values, *arguments[position])
            if literal is not None:
                token, words = literal
                if words.strip():
                    yield token, (path.as_posix(), sink, position + 1, words)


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
            has_lookups = LOOKUP_NAMES.search(source) or path in KEY_TABLES or path in (LOGIN_RESULTS, TALL_TITLES)
            has_sinks = path.parts[1] in ("client", "server") and SINK_NAMES.search(source)
            if not has_lookups and not has_sinks:
                continue
            tokens = [token for token in CPP_TOKEN.finditer(source) if token.lastgroup != "comment"]
            values = [token[0] for token in tokens]
            try:
                if has_lookups:
                    for lookups in (direct_lookups(tokens, values), named_lookups(path, tokens, values)):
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
        for key in sorted(catalogs[CLIENT_CATALOG] & catalogs[SERVER_CATALOG]):
            errors.append(f"{CLIENT_CATALOG}: key {key!r} also exists in {SERVER_CATALOG}")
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
