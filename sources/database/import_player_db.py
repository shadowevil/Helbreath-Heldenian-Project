"""Import the per-account accounts/<name>.db files and the operator tables into player.db (HH-0146, d-044).

The server before HH-0146 kept one SQLite file per account (accounts/<lowercase name>.db, v6 tables) and the
operator tables (admins, admin_command_permissions, banned_list) in the generated gamedata.db, with automatic IP
bans appended to gameconfigs/bannedlist.cfg. player.db holds all of them (sources/server/db/player_schema.cpp).

The sources are only read: each is opened read-only and immutable, refused when a -journal, -wal or -shm lies beside
it, and hashed (SHA-256) before and after; a changed hash fails the run. The output is a NEW file built from
--template, an empty player.db the new server's ensure created (so its structure and Schemata fingerprint are the
server's own); the importer only INSERTs, by SQL copy from the attached source (bytes and storage classes kept).

Modes:
  --dry-run   check everything and report what would be imported; writes nothing.
  (default)   import into <out>.importing (refused if --out exists), verify it, and rename it to --out only when
              the verify passes; a failed verify leaves <out>.importing for inspection.
  --verify    compare an existing --out with the sources, field by field (typeof and bytes), both directions.

Nothing printed or logged carries a value: no password hash, salt, e-mail, IP or row content. Mismatch lines name
the table, the row key and the column. Account and character names appear as row keys.

Usage:
  python import_player_db.py --accounts DIR --operator-db GAMEDATA_DB [--bannedlist FILE]
                             --template EMPTY_PLAYER_DB --out PLAYER_DB [--dry-run | --verify]
"""
import argparse
import hashlib
import pathlib
import shutil
import sqlite3
import sys

# v6 account tables and their row keys; child tables key on (character_name, <index>).
ACCOUNT_TABLES = {
    "accounts": ("account_name",),
    "characters": ("character_name",),
    "character_items": ("character_name", "slot"),
    "character_bank_items": ("character_name", "slot"),
    "character_item_positions": ("character_name", "slot"),
    "character_item_equips": ("character_name", "slot"),
    "character_magic_mastery": ("character_name", "magic_index"),
    "character_skill_mastery": ("character_name", "skill_index"),
    "character_skill_ssn": ("character_name", "skill_index"),
    "block_list": ("blocked_account_name",),
}
CHILD_TABLES = [t for t in ACCOUNT_TABLES if t.startswith("character_")]
# In every account file and not imported: the file's own schema bookkeeping.
SKIPPED_TABLES = {"meta", "hb_migrations"}
# block_list gains its owner in player.db (the old file was the owner).
OWNER_COLUMN = "account_name"

OPERATOR_TABLES = {
    "admins": ("account_name",),
    "admin_command_permissions": ("command",),
    "banned_list": ("ip_address",),
}
# player.db tables that are not imported: the channel stamp and Schemata's own.
TEMPLATE_ONLY = {"database_environment", "__schemata_meta"}

# The key of a player.db row: block_list is keyed by its owner too.
TARGET_KEYS = dict(ACCOUNT_TABLES, block_list=(OWNER_COLUMN, "blocked_account_name"), **OPERATOR_TABLES)


class Refused(Exception):
    pass


# SQLite's NOCASE folds ASCII A-Z only; str.lower() / casefold() fold far more and would disagree with player.db's keys.
_NOCASE = str.maketrans("ABCDEFGHIJKLMNOPQRSTUVWXYZ", "abcdefghijklmnopqrstuvwxyz")


def nocase(text):
    return text.translate(_NOCASE)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def uri(path, query):
    return "file:" + pathlib.Path(path).resolve().as_posix() + "?" + query


def open_source(path):
    for suffix in ("-journal", "-wal", "-shm"):
        if pathlib.Path(str(path) + suffix).exists():
            raise Refused("%s: a %s file lies beside it (the file may be in use or need recovery); stop the server "
                          "and let SQLite recover it on a copy first" % (path.name, suffix))
    return sqlite3.connect(uri(path, "mode=ro&immutable=1"), uri=True)


def columns(con, table, schema="main"):
    return [r[1] for r in con.execute('SELECT * FROM pragma_table_info(?, ?)', (table, schema))]


def tables(con, schema="main"):
    return {r[0] for r in con.execute(
        "SELECT name FROM %s.sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite\\_%%' ESCAPE '\\'" % schema)}


def qident(name):
    return '"' + name.replace('"', '""') + '"'


class Plan:
    """Everything read from the sources, checked, before anything is written."""

    def __init__(self):
        self.accounts = []          # (stem, path)
        self.skipped_files = []     # names in the accounts folder that are not .db files
        self.hashes = {}            # path -> sha256 before
        self.account_keys = {}      # nocase() account -> file stem
        self.character_keys = {}    # nocase() character -> file stem
        self.counts = {}            # table -> rows
        self.banned_cfg = []        # IPs from bannedlist.cfg (never printed)


def check_template(template):
    con = sqlite3.connect(uri(template, "mode=ro"), uri=True)
    try:
        found = tables(con)
        expected = set(ACCOUNT_TABLES) | set(OPERATOR_TABLES) | TEMPLATE_ONLY
        if found != expected:
            raise Refused("template %s: tables %s, expected %s (is it a player.db the new server ensured?)"
                          % (template, sorted(found), sorted(expected)))
        for t in sorted(expected - TEMPLATE_ONLY):
            if con.execute("SELECT COUNT(*) FROM %s" % qident(t)).fetchone()[0]:
                raise Refused("template %s: table %s is not empty" % (template, t))
        if con.execute("SELECT COUNT(*) FROM database_environment").fetchone()[0] != 1:
            raise Refused("template %s: no channel stamp (database_environment)" % template)
        return {t: columns(con, t) for t in expected - TEMPLATE_ONLY}
    finally:
        con.close()


def read_accounts(folder, template_columns, plan):
    folder = pathlib.Path(folder)
    for path in sorted(folder.iterdir()):
        if not path.is_file():
            continue
        if path.suffix != ".db":
            plan.skipped_files.append(path.name)
            continue
        plan.accounts.append((path.stem, path))
    if not plan.accounts:
        raise Refused("no .db files in %s" % folder)

    for stem, path in plan.accounts:
        plan.hashes[path] = sha256(path)
        con = open_source(path)
        try:
            found = tables(con)
            extra = found - set(ACCOUNT_TABLES) - SKIPPED_TABLES
            missing = set(ACCOUNT_TABLES) - found
            if extra or missing:
                raise Refused("%s: tables beyond the v6 baseline %s, missing %s" % (path.name, sorted(extra), sorted(missing)))
            for t in ACCOUNT_TABLES:
                want = [c for c in template_columns[t] if not (t == "block_list" and c == OWNER_COLUMN)]
                have = columns(con, t)
                if set(have) != set(want):
                    raise Refused("%s: %s columns differ from player.db's: not in player.db %s, missing %s"
                                  % (path.name, t, sorted(set(have) - set(want)), sorted(set(want) - set(have))))
                plan.counts[t] = plan.counts.get(t, 0) + con.execute("SELECT COUNT(*) FROM %s" % qident(t)).fetchone()[0]

            names = [r[0] for r in con.execute("SELECT account_name FROM accounts")]
            if names != [stem] or stem != nocase(stem):
                raise Refused("%s: needs exactly one accounts row named after the file in lowercase (found %d row(s)%s)"
                              % (path.name, len(names), "" if len(names) != 1 else ", name differs"))
            other = con.execute("SELECT COUNT(*) FROM characters WHERE account_name IS NOT ?", (stem,)).fetchone()[0]
            if other:
                raise Refused("%s: %d character(s) belong to another account name" % (path.name, other))
            for t in CHILD_TABLES:
                orphans = con.execute("SELECT COUNT(*) FROM %s WHERE character_name NOT IN (SELECT character_name "
                                      "FROM characters)" % qident(t)).fetchone()[0]
                if orphans:
                    raise Refused("%s: %d %s row(s) name no character of this account" % (path.name, orphans, t))
            for t, key in ACCOUNT_TABLES.items():
                nulls = " OR ".join("%s IS NULL" % qident(k) for k in key)
                if con.execute("SELECT COUNT(*) FROM %s WHERE %s" % (qident(t), nulls)).fetchone()[0]:
                    raise Refused("%s: %s has a row with an empty key" % (path.name, t))

            folded = nocase(stem)
            if folded in plan.account_keys:
                raise Refused("account name collision (case ignored): %s.db and %s.db" % (plan.account_keys[folded], stem))
            plan.account_keys[folded] = stem
            for (name,) in con.execute("SELECT character_name FROM characters"):
                key = nocase(name)
                if key in plan.character_keys:
                    raise Refused("character name collision (case ignored): '%s' in %s.db and %s.db"
                                  % (name, plan.character_keys[key], stem))
                plan.character_keys[key] = stem
            # names that collide only without case inside one file (the old binary key allowed them)
            for t, key in ACCOUNT_TABLES.items():
                folded_key = ", ".join("%s COLLATE NOCASE" % qident(k) for k in key)
                dupes = con.execute("SELECT COUNT(*) FROM (SELECT 1 FROM %s GROUP BY %s HAVING COUNT(*) > 1)"
                                    % (qident(t), folded_key)).fetchone()[0]
                if dupes:
                    raise Refused("%s: %s has %d key(s) that differ only in case" % (path.name, t, dupes))
        finally:
            con.close()


def read_operators(operator_db, bannedlist, template_columns, plan):
    plan.hashes[operator_db] = sha256(operator_db)
    con = open_source(operator_db)
    try:
        for t, key in OPERATOR_TABLES.items():
            have = columns(con, t)
            if set(have) != set(template_columns[t]):
                raise Refused("%s: %s columns differ from player.db's: %s vs %s"
                              % (operator_db.name, t, sorted(have), sorted(template_columns[t])))
            nulls = " OR ".join("%s IS NULL" % qident(k) for k in key)
            if con.execute("SELECT COUNT(*) FROM %s WHERE %s" % (qident(t), nulls)).fetchone()[0]:
                raise Refused("%s: %s has a row with an empty key" % (operator_db.name, t))
            plan.counts[t] = con.execute("SELECT COUNT(*) FROM %s" % qident(t)).fetchone()[0]
        dupes = con.execute("SELECT COUNT(*) FROM (SELECT 1 FROM admins GROUP BY account_name COLLATE NOCASE "
                            "HAVING COUNT(*) > 1)").fetchone()[0]
        if dupes:
            raise Refused("%s: admins has account names that differ only in case" % operator_db.name)
        db_ips = {r[0] for r in con.execute("SELECT ip_address FROM banned_list")}
    finally:
        con.close()
    if bannedlist is not None and bannedlist.exists():
        plan.hashes[bannedlist] = sha256(bannedlist)
        for line in bannedlist.read_text(encoding="utf-8", errors="replace").splitlines():
            name, sep, value = line.partition("=")
            if sep and name.strip() == "banned-ip" and value.strip() and value.strip() not in db_ips:
                if value.strip() not in plan.banned_cfg:
                    plan.banned_cfg.append(value.strip())


def check_unchanged(plan):
    changed = [p.name for p, h in plan.hashes.items() if sha256(p) != h]
    if changed:
        raise Refused("source file(s) changed while the importer ran: %s" % ", ".join(changed))


def import_into(plan, template, out, operator_db):
    tmp = out.with_name(out.name + ".importing")
    if tmp.exists():
        raise Refused("%s exists (an interrupted import?); remove it first" % tmp)
    shutil.copyfile(template, tmp)
    con = sqlite3.connect(str(tmp), uri=True, isolation_level=None)
    try:
        con.execute("PRAGMA foreign_keys = ON")
        # SQLite attaches only outside a transaction: one transaction per source; a failure deletes the whole file
        for stem, path in plan.accounts:
            con.execute("ATTACH DATABASE ? AS src", (uri(path, "mode=ro&immutable=1"),))
            con.execute("BEGIN IMMEDIATE")
            # parents first, for the foreign keys
            for t in ["accounts", "characters"] + CHILD_TABLES + ["block_list"]:
                names = ", ".join(qident(c) for c in columns(con, t, "src"))
                if t == "block_list":
                    con.execute("INSERT INTO main.block_list (%s, %s) SELECT ?, %s FROM src.block_list"
                                % (qident(OWNER_COLUMN), names, names), (stem,))
                else:
                    con.execute("INSERT INTO main.%s (%s) SELECT %s FROM src.%s" % (qident(t), names, names, qident(t)))
            con.execute("COMMIT")
            con.execute("DETACH DATABASE src")
        con.execute("ATTACH DATABASE ? AS src", (uri(operator_db, "mode=ro&immutable=1"),))
        con.execute("BEGIN IMMEDIATE")
        for t in OPERATOR_TABLES:
            names = ", ".join(qident(c) for c in columns(con, t, "src"))
            con.execute("INSERT INTO main.%s (%s) SELECT %s FROM src.%s" % (qident(t), names, names, qident(t)))
        for ip in plan.banned_cfg:
            con.execute("INSERT OR IGNORE INTO main.banned_list (ip_address) VALUES (?)", (ip,))
        con.execute("COMMIT")
        con.execute("DETACH DATABASE src")
        problems = con.execute("PRAGMA foreign_key_check").fetchall()
        if problems:
            raise Refused("foreign key check failed on %d row(s)" % len(problems))
        integrity = con.execute("PRAGMA integrity_check").fetchone()[0]
        if integrity != "ok":
            raise Refused("integrity check failed: %s" % integrity)
        # one self-contained file: no -wal beside it
        con.execute("PRAGMA journal_mode = DELETE")
    except Exception:
        con.close()
        tmp.unlink()
        raise
    con.close()
    return tmp


# ---------------------------------------------------------------- verify

def cells(con, table, key, schema="main", where="", params=()):
    """{key tuple (NOCASE-folded text): {column: (typeof, hex)}} for every row."""
    cols = columns(con, table, schema)
    select = ", ".join("typeof(%s), hex(%s)" % (qident(c), qident(c)) for c in cols)
    key_select = ", ".join(qident(k) for k in key)
    out = {}
    for row in con.execute("SELECT %s, %s FROM %s.%s %s" % (key_select, select, schema, qident(table), where), params):
        k = tuple(nocase(v) if isinstance(v, str) else v for v in row[:len(key)])
        values = row[len(key):]
        out[k] = {c: (values[2 * i], values[2 * i + 1]) for i, c in enumerate(cols)}
    return out


def digest(rows):
    h = hashlib.sha256()
    for k in sorted(rows, key=repr):
        h.update(repr(k).encode())
        for c in sorted(rows[k]):
            h.update(("%s=%s:%s;" % (c, rows[k][c][0], rows[k][c][1])).encode())
    return h.hexdigest()


def verify(plan, out, operator_db):
    expected = {t: {} for t in TARGET_KEYS}
    for stem, path in plan.accounts:
        con = open_source(path)
        try:
            for t, key in ACCOUNT_TABLES.items():
                rows = cells(con, t, key)
                if t == "block_list":
                    owner = (("text", stem.encode().hex().upper()))
                    rows = {(nocase(stem),) + k: dict(v, **{OWNER_COLUMN: owner}) for k, v in rows.items()}
                expected[t].update(rows)
        finally:
            con.close()
    con = open_source(operator_db)
    try:
        for t, key in OPERATOR_TABLES.items():
            expected[t].update(cells(con, t, key))
    finally:
        con.close()
    for ip in plan.banned_cfg:
        expected["banned_list"].setdefault((nocase(ip),), {"ip_address": ("text", ip.encode().hex().upper())})

    con = sqlite3.connect(uri(out, "mode=ro"), uri=True)
    mismatches = []
    report = []
    try:
        for t, key in TARGET_KEYS.items():
            actual = cells(con, t, key)
            want = expected[t]
            for k in sorted(set(want) - set(actual), key=repr):
                mismatches.append("%s %s: row missing from player.db" % (t, k))
            for k in sorted(set(actual) - set(want), key=repr):
                mismatches.append("%s %s: row in player.db that no source has" % (t, k))
            for k in sorted(set(want) & set(actual), key=repr):
                for c in sorted(set(want[k]) | set(actual[k])):
                    if want[k].get(c) != actual[k].get(c):
                        mismatches.append("%s %s column %s: differs (type or bytes)" % (t, k, c))
            same = digest(want) == digest(actual)
            report.append("  %-26s source %5d  player.db %5d  digest %s" % (t, len(want), len(actual), "equal" if same else "DIFFERS"))
        pw_total = len(expected["accounts"])
        actual_accounts = cells(con, "accounts", ACCOUNT_TABLES["accounts"])
        pw_equal = sum(1 for k, v in expected["accounts"].items() if k in actual_accounts and all(
            v.get(c) == actual_accounts[k].get(c) for c in ("password_hash", "password_salt")))
        fk = con.execute("PRAGMA foreign_key_check").fetchall()
        integrity = con.execute("PRAGMA integrity_check").fetchone()[0]
    finally:
        con.close()
    return report, mismatches, (pw_equal, pw_total), len(fk), integrity


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--accounts", required=True, type=pathlib.Path)
    ap.add_argument("--operator-db", required=True, type=pathlib.Path)
    ap.add_argument("--bannedlist", type=pathlib.Path)
    ap.add_argument("--template", required=True, type=pathlib.Path)
    ap.add_argument("--out", required=True, type=pathlib.Path)
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--dry-run", action="store_true")
    mode.add_argument("--verify", action="store_true")
    args = ap.parse_args()

    try:
        template_columns = check_template(args.template)
        plan = Plan()
        read_accounts(args.accounts, template_columns, plan)
        read_operators(args.operator_db, args.bannedlist, template_columns, plan)

        print("sources: %d account file(s), %d character(s); operator DB %s%s"
              % (len(plan.accounts), len(plan.character_keys), args.operator_db.name,
                 ", bannedlist.cfg %d new IP(s)" % len(plan.banned_cfg) if args.bannedlist else ""))
        if plan.skipped_files:
            print("not imported (not .db): %s" % ", ".join(plan.skipped_files))
        print("not imported (each file's own bookkeeping): tables %s" % ", ".join(sorted(SKIPPED_TABLES)))
        for t in list(ACCOUNT_TABLES) + list(OPERATOR_TABLES):
            print("  %-26s %5d row(s)" % (t, plan.counts.get(t, 0)))

        if args.dry_run:
            check_unchanged(plan)
            print("dry run: checks passed, nothing written")
            return 0
        # The import writes <out>.importing and verifies that; only a passing verify renames it to --out, so a
        # player.db at --out has always passed.
        target = args.out
        if not args.verify:
            if args.out.exists():
                raise Refused("%s exists; the importer never writes into an existing player.db" % args.out)
            target = import_into(plan, args.template, args.out, args.operator_db)
            print("imported into %s" % target)
        elif not args.out.exists():
            raise Refused("%s does not exist" % args.out)

        report, mismatches, (pw_equal, pw_total), fk, integrity = verify(plan, target, args.operator_db)
        check_unchanged(plan)
        print("verify (field by field, typeof and bytes, both directions):")
        for line in report:
            print(line)
        print("password hash and salt byte-equal: %d of %d account(s)" % (pw_equal, pw_total))
        print("foreign key problems: %d; integrity: %s" % (fk, integrity))
        for line in mismatches:
            print("MISMATCH " + line)
        print("mismatches: %d" % len(mismatches))
        print("sources unchanged (SHA-256 before and after): %d file(s)" % len(plan.hashes))
        passed = not mismatches and fk == 0 and integrity == "ok" and pw_equal == pw_total
        if target != args.out:
            if passed:
                target.rename(args.out)
                print("verify passed: renamed to %s" % args.out)
            else:
                print("verify FAILED: left as %s (not renamed); inspect it, then delete it" % target)
        return 0 if passed else 1
    except Refused as refusal:
        print("REFUSED: %s" % refusal)
        return 2


if __name__ == "__main__":
    sys.exit(main())
