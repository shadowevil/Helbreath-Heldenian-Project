# SQL source directory (`sources/database/`)

The source of truth for the server's world content; the server's `world.db` is built from it by migration.
**The full reference is `sources/database/README.md` and each script's docstring; this file points and
summarises, it does not repeat.** Rewritten for HH-0149 (2026-11-27) from that README and the scripts.

## Layout

```
sources/database/
  gamedata/  mapinfo/            one <table>.data.sql (rows only) per world table
  world/tables.txt               the tables in seed order (parents first)
  world/data/0001_seed_world_content.sql   generated from the sidecars; never edited by hand
  build_world_seed.py            sidecars -> 0001
  extract_databases.py           world.db -> sidecars (read-only on world.db)
  build_databases.py             the one command after any edit
  import_player_db.py            one-time import of accounts/ and the operator tables into player.db
```

- Table structure is the Schemata model in code (`sources/server/db/world_model.cpp`), not files here.
- Sidecars: one `INSERT` per line, sorted by primary key; UTF-8 stored verbatim, marked `-text` in
  `.gitattributes`. Never normalise their line endings.

## Rules

- Edit a sidecar or `world.db` (the `tools/` editors), stop the server, then run
  `python sources/database/build_databases.py` (`--dry-run` for the plan, `--check` to test). It writes
  `world.db`'s rows back, regenerates 0001, and deletes a DEV `world.db` so the next start rebuilds it;
  deploy the server first.
- It refuses, with nothing written, when both sides were edited, when a `world.db` that ran an older 0001
  differs from the sidecars, when a TEST or PROD `world.db` would need a rewritten 0001 (they need a new
  migration), and when a `world.db` to delete is still open.
- Never delete a migration file from `world/data/`; never put player data or password hashes here.
- `player.db` (accounts, characters, and the operator tables `admins`, `banned_list`,
  `admin_command_permissions`, d-044) has no source files here.

## Deploy

Deploy copies `world/data/*.sql` to `game/server/migrations/world/` and never builds, copies or deletes a
`.db`. The server's Schemata ensure creates `world.db` and runs 0001 on start.

## The sql component

`sql_release` in `version.h` is the third hand-assigned release, shown in the server banner (`SQL:`) and
in-game `/version` (`sql ...`). Schema
or seed changes are what move it, by the user's decision (`release-versioning.md`).
