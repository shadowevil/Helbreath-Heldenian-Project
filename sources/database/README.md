# Database SQL source

This directory is the source of truth for the server's **world content** (items, NPCs, magic, skills, shops,
drops, quests, maps and the rest of the static game data). The server's `world.db` is built from it, never
the other way round, except through `build_databases.py`, which writes an edit made in `world.db` back here.
Rewritten for HH-0149 (2026-11-27); the per-rule detail lives in each script's docstring, which this page
points to and does not repeat.

Contents: Layout - How world.db is made - Editing world content - Safety - Player database.

## Layout

```
sources/database/
  gamedata/  mapinfo/          one <table>.data.sql (rows) per world table; the folder is only the table's group
  world/tables.txt             the world tables in seed order (parents first): <folder>/<table> per line
  world/data/0001_seed_world_content.sql   the seed migration, generated from the sidecars (never edited)
  build_world_seed.py          sidecars -> 0001 (--check: is 0001 current)
  extract_databases.py         world.db -> sidecars (--dry-run, --check); read-only on world.db
  build_databases.py           the one command after any edit: see "Editing world content"
  import_player_db.py          accounts/<name>.db + the old operator tables -> player.db (one-time, HH-0146)
```

- **No structure files.** A table's structure is the Schemata model in code,
  `sources/server/db/world_model.cpp`; only rows live here.
- **Sidecar format** (`<table>.data.sql`): one `INSERT INTO "<t>" (<columns>) VALUES (...);` per line, sorted
  by primary key (rowid if none), columns in table order, blobs as `X'hex'`, floats via `repr()`, newlines
  inside text rebuilt with `char()`. An empty table has an empty sidecar. Other readers rely on this shape
  (`tools/parchment_map`, `sources/build_tools/gen_client_recipes.py`).
- **Bytes are stored verbatim**, UTF-8; some rows hold non-ASCII text on purpose. `.gitattributes` marks
  `sources/database/**/*.sql` as `-text`, so git never rewrites them. Never normalise their line endings.

## How world.db is made

`build_world_seed.py` concatenates the sidecars, in `world/tables.txt` order, into
`world/data/0001_seed_world_content.sql`. Deploy copies `world/data/*.sql` to `game/server/migrations/world/`.
On start the server's Schemata ensure creates the tables from the model and runs 0001 once into a new
`world.db` (`paths.databases.world` in `server.json`), recording 0001's checksum. A `world.db` that ran
another 0001 refuses a changed one at boot. Deploy never builds, copies or touches a `.db`.

## Editing world content

Edit either end, then run one command (stop the server first):

```
python sources/database/build_databases.py [--world FILE] [--keep-world]   plan, then write
python sources/database/build_databases.py --dry-run                       print the plan only
python sources/database/build_databases.py --check                         exit 1 when anything is out of date
```

- **In `world.db`** (the `tools/` editors, or by hand): the run writes `world.db`'s rows back into the
  sidecars, regenerates 0001, and deletes a DEV `world.db`; deploy the server, and its next start rebuilds
  `world.db` from the new 0001.
- **In a sidecar, by hand:** run the same command (not `build_world_seed.py` alone while a `world.db` exists:
  that leaves a `world.db` built from the old 0001, which is then refused as stale). The hand edit wins over
  an unchanged `world.db`.
- **Both sides edited since 0001**, or a `world.db` that **predates the current 0001** (it ran an older one:
  0001 was regenerated since, or the branch changed) and whose rows differ from the sidecars: refused,
  nothing written. The message says how to make the two sides agree; it never asks to delete a `world.db`
  that may hold unextracted edits.
- **A new table:** add it to the model, then a line to `world/tables.txt` under its folder and an empty
  sidecar; with a `world.db` present the list's order is always rewritten to its foreign keys.

The decision table (current 0001, sidecars and `world.db` compared in memory before any write) and every
refusal are in `build_databases.py`'s docstring. `--check` compares 0001 with the sidecars, and the sidecars,
the list and the recorded 0001 with a `world.db` when one exists (it says SKIPPED when none does).

## Safety

- **Stop the server first.** The run refuses to delete a `world.db` with a `-wal`, `-shm` or `-journal`
  beside it. On Windows it also refuses one it cannot move aside (held open); on Linux a rename succeeds while
  the file is open, so the side-file check is the only guard there.
- **Only DEV is deleted.** A TEST or PROD `world.db` that did not run the 0001 the run leaves behind is
  refused, also with `--keep-world`: such a database needs a new migration, never a rewritten 0001. A
  `world.db` without its `database_environment` stamp is refused.
- **Nothing half-applied.** Every check runs before the first write; files are written through temp files
  (`.<name>.<pid>.tmp`), and a failed write puts every file back and moves `world.db` back.
- **Never delete a migration file** from `world/data/`: deploy prunes it from `game/server/migrations/world/`
  and every `world.db` that recorded it is refused at boot. Supersede it with a baseline instead.
- The scripts never write into a `.db` and never touch `player.db`.

## Player database

`player.db` (`paths.databases.player`) holds the accounts, characters, block lists and the operator tables
(`admins`, `banned_list`, `admin_command_permissions`; d-044, HH-0146). Its structure is the model
`sources/server/db/player_schema.cpp`; it has no files here and no seed, and **never any player data or
password hashes here**. The per-account `accounts/<name>.db` files it replaced are imported once with
`import_player_db.py` (`--dry-run`, `--verify`), read-only against them; `accounts/` is kept until the user
retires it.
