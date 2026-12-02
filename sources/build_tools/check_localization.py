"""Validate the enUS catalogs, literal calls and the named dynamic key sources below.

The scanner reads source before preprocessing and treats server_text namespace aliases
as file-wide. It does not resolve arbitrary C++ expressions or detect unlocalized draw calls.
"""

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


def source_lookups(errors):
    for folder in ("sources/client", "sources/server", "sources/dependencies/shared"):
        for filename in sorted((ROOT / folder).rglob("*")):
            if filename.suffix not in (".cpp", ".cc", ".cxx", ".h", ".hpp", ".inl"):
                continue
            path = filename.relative_to(ROOT)
            # Some older source comments contain Windows-1252 bytes. Keep them
            # opaque to the scanner, while requiring UTF-8 in both catalogs.
            source = filename.read_text(encoding="utf-8", errors="surrogateescape")
            if not LOOKUP_NAMES.search(source) and path not in KEY_TABLES and path != LOGIN_RESULTS:
                continue
            tokens = [token for token in CPP_TOKEN.finditer(source) if token.lastgroup != "comment"]
            values = [token[0] for token in tokens]
            try:
                for lookups in (direct_lookups(tokens, values), named_lookups(path, tokens, values)):
                    for catalog, token, key, suffixes in lookups:
                        line = source.count("\n", 0, token.start()) + 1
                        yield f"{path}:{line}", catalog, key, suffixes
            except ValueError as error:
                errors.append(f"{path}: {error}")


def screen_lookups(path):
    with (ROOT / path).open(encoding="utf-8") as config:
        screens = json.load(config)["screens"]
    for name, screen in screens.items():
        for index, layer in enumerate(screen["layers"], start=1):
            if layer.get("draw") == "text":
                yield f"{path} ({name}, layer {index})", CLIENT_CATALOG, layer.get("key"), ("",)


def check_lookups(lookups, catalogs, errors):
    for location, catalog, key, suffixes in lookups:
        if not isinstance(key, str) or not DOTTED_KEY.fullmatch(key):
            errors.append(f"{location}: invalid dotted localization key {key!r}")
            continue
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
        check_lookups(source_lookups(errors), catalogs, errors)
        try:
            check_lookups(screen_lookups(screen_config), catalogs, errors)
        except (ValueError, KeyError, TypeError, AttributeError) as error:
            errors.append(f"{screen_config}: {error}")
    except (OSError, UnicodeError) as error:
        errors.append(str(error))

    if errors:
        for error in errors:
            message = error.encode("ascii", errors="backslashreplace").decode("ascii")
            print(f"Localization error: {message}", file=sys.stderr)
        return 1
    print("Localization catalogs and key references verified.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
