#!/usr/bin/env python
"""Compare a Schemata world.db with the legacy gamedata.db + mapinfo.db it replaces (HH-0144).

Opens all three read-only and, for every world table (the list build_world_seed.py seeds), compares:
  columns    PRAGMA table_info: name, declared type, NOT NULL, default, primary-key position (the model's
             deliberate, value-neutral changes are normalised away: see ACCEPTED_KEY_CHANGES and normal_default)
  checks     the CHECK expressions in sqlite_master.sql, normalised (case, whitespace, top-level AND split)
  indexes    the named secondary indexes: name, columns, unique (SQLite's own autoindexes left out)
  keys       PRAGMA foreign_key_list: column, referenced table and column, ON DELETE
  rows       the row count and a sha256 over every row in rowid order, each cell as typeof() and quote()
  sequence   the sqlite_sequence counter of an AUTOINCREMENT table
and that world.db holds no other table than those, Schemata's own __schemata_* and the database_environment
stamp. A table that cannot be read (a missing column, a broken file) is reported as a difference. Nothing is
written to any file.

Usage:
    python compare_world.py --old-dir DIR --world FILE
        DIR holds the legacy gamedata.db and mapinfo.db (built by build_databases.py --output-dir DIR)
Exit status: 0 identical, 1 any difference (each one printed), 2 a file cannot be opened.
"""

import argparse
import hashlib
import os
import re
import sqlite3
import sys
import urllib.parse

import build_world_seed as seed

WORLD_OWN = {"database_environment"}


def open_ro(path):
    if not os.path.isfile(path):
        raise FileNotFoundError(path)
    uri = "file:%s?mode=ro" % urllib.parse.quote(os.path.abspath(path).replace("\\", "/"))
    return sqlite3.connect(uri, uri=True)


# Differences the model makes on purpose, which change no value a loader reads:
# - a primary-key column is declared NOT NULL (Schemata always does; SQLite never let an INTEGER PRIMARY KEY be
#   NULL, and only its legacy quirk let a TEXT one be)
# - DEFAULT NULL is no default, and DEFAULT "" (an identifier SQLite falls back to reading as text) is DEFAULT ''
# - summon_thresholds' key to npc_configs_old, a table that exists nowhere, is gone
ACCEPTED_KEY_CHANGES = {"summon_thresholds": [("npc_id", "npc_configs_old", "npc_id", "NO ACTION")]}


def normal_default(value):
    if value is None or value.upper() == "NULL":
        return None
    return "''" if value == '""' else value


def columns(con, table):
    out = []
    for _cid, name, ctype, notnull, default, pk in con.execute('PRAGMA table_info("%s")' % table):
        out.append((name, ctype.upper(), 1 if pk else notnull, normal_default(default), pk))
    return out


def indexes(con, table):
    out = []
    for _seq, name, unique, origin, _partial in con.execute('PRAGMA index_list("%s")' % table):
        if origin == "pk" or name.startswith("sqlite_autoindex_"):
            continue
        cols = [r[2] for r in con.execute('PRAGMA index_info("%s")' % name)]
        out.append((name, tuple(cols), unique))
    return sorted(out)


def foreign_keys(con, table):
    return sorted((r[3], r[2], r[4], r[6]) for r in con.execute('PRAGMA foreign_key_list("%s")' % table))


CHECK_RE = re.compile(r"\bCHECK\s*\(", re.IGNORECASE)


def split_top_level_and(expression):
    """'a >= 0 AND a < 50' -> ['a >= 0', 'a < 50'], at parenthesis depth 0 only (as Schemata matches CHECKs)."""
    parts, depth, start, i = [], 0, 0, 0
    upper = expression.upper()
    while i < len(expression):
        ch = expression[i]
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        elif depth == 0 and upper.startswith(" AND ", i):
            parts.append(expression[start:i])
            start = i + 5
            i += 4
        i += 1
    parts.append(expression[start:])
    return parts


def checks(con, table):
    """Every CHECK expression in the table's CREATE TABLE, normalised: lower case, no whitespace, top-level ANDs
    split, sorted. Constraint names and which column carries a CHECK are left out: neither changes a value."""
    row = con.execute("SELECT sql FROM sqlite_master WHERE type = 'table' AND name = ?", (table,)).fetchone()
    sql = row[0] if row and row[0] else ""
    out = []
    for match in CHECK_RE.finditer(sql):
        depth, i = 1, match.end()
        while i < len(sql) and depth:
            depth += {"(": 1, ")": -1}.get(sql[i], 0)
            i += 1
        for part in split_top_level_and(sql[match.end():i - 1]):
            text = re.sub(r"\s+", "", part).lower()
            while text.startswith("(") and text.endswith(")"):
                text = text[1:-1]
            out.append(text)
    return sorted(out)


def rows(con, table, names):
    # [name], not "name": SQLite reads a double-quoted name no column has as a text literal, so a missing column
    # would hash as a constant instead of failing
    cells = ", ".join("typeof([%s]), quote([%s])" % (n, n) for n in names)
    digest = hashlib.sha256()
    count = 0
    for row in con.execute('SELECT %s FROM "%s" ORDER BY rowid' % (cells, table)):
        digest.update(repr(row).encode("utf-8"))
        count += 1
    return count, digest.hexdigest()


def sequence(con, table):
    if con.execute("SELECT 1 FROM sqlite_master WHERE name = 'sqlite_sequence'").fetchone() is None:
        return None
    row = con.execute("SELECT seq FROM sqlite_sequence WHERE name = ?", (table,)).fetchone()
    return row[0] if row else None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--old-dir", required=True)
    ap.add_argument("--world", required=True)
    args = ap.parse_args()

    try:
        old = {kind: open_ro(os.path.join(args.old_dir, kind + ".db")) for kind in seed.SOURCE_KINDS}
        world = open_ro(args.world)
    except (OSError, sqlite3.Error) as error:
        print("compare_world: cannot open %s" % error)
        return 2

    differences = []
    tables = seed.world_tables()
    expected = {table for _, table in tables}
    present = {r[0] for r in world.execute("SELECT name FROM sqlite_master WHERE type = 'table'")}
    for name in sorted(present - expected - WORLD_OWN):
        if not name.startswith("__schemata_") and not name.startswith("sqlite_"):
            differences.append("world.db has a table the legacy files do not: %s" % name)

    total_rows = 0
    print("%-28s %8s  %s" % ("table", "rows", "result"))
    for kind, table in tables:
        if table not in present:
            differences.append("%s: missing from world.db" % table)
            continue
        try:
            found, row_count = compare_table(old[kind], world, table)
        except sqlite3.Error as error:
            found, row_count = ["cannot be read: %s" % error], 0
        total_rows += row_count
        print("%-28s %8d  %s" % (table, row_count, "identical" if not found else "DIFFERS"))
        differences.extend("%s (%s.db): %s" % (table, kind, f) for f in found)

    print("%d tables, %d rows compared" % (len(tables), total_rows))
    for line in differences:
        print("DIFF " + line)
    print("compare_world: %s" % ("identical" if not differences else "%d difference(s)" % len(differences)))
    return 1 if differences else 0


def compare_table(src, world, table):
    """(differences, legacy row count) for one table; sqlite3 errors propagate to the caller."""
    found = []
    old_cols, new_cols = columns(src, table), columns(world, table)
    if old_cols != new_cols:
        for a, b in zip(old_cols, new_cols):
            if a != b:
                found.append("column %s -> %s" % (a, b))
        if len(old_cols) != len(new_cols):
            found.append("column count %d -> %d" % (len(old_cols), len(new_cols)))
    if checks(src, table) != checks(world, table):
        found.append("checks %s -> %s" % (checks(src, table), checks(world, table)))
    if indexes(src, table) != indexes(world, table):
        found.append("indexes %s -> %s" % (indexes(src, table), indexes(world, table)))
    old_keys = [k for k in foreign_keys(src, table) if k not in ACCEPTED_KEY_CHANGES.get(table, [])]
    if old_keys != foreign_keys(world, table):
        found.append("foreign keys %s -> %s" % (old_keys, foreign_keys(world, table)))
    names = [c[0] for c in old_cols]
    old_rows, new_rows = rows(src, table, names), rows(world, table, names)
    if old_rows != new_rows:
        found.append("rows %d/%s -> %d/%s" % (old_rows[0], old_rows[1][:12], new_rows[0], new_rows[1][:12]))
    if sequence(src, table) != sequence(world, table):
        found.append("sqlite_sequence %s -> %s" % (sequence(src, table), sequence(world, table)))
    return found, old_rows[0]


if __name__ == "__main__":
    sys.exit(main())
