# Decisions: action system and time

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-040 Action overhaul keeps today's feel and frame timings, SDL structure, 100 ms post-action hold. Before changing actions or combat timing.
- d-041 Server time sync like SDL's; the General tab shows date, time and server time with seconds. Before changing time sync or that tab.
- d-042 Animations rebuilt as a smooth, tweakable system. Before changing animation tables or entity motion.
- d-043 SDL entity framework on SQLite; databases gamedata / player / world; server config in JSON. Before database, schema or config work.
- d-044 Database migration rulings (models define structure, operator tables in player.db, JSON template + local override). Before database or config work.
- d-049 Cut over completely: no compile switches or parallel old/new paths once the new one is verified. Before planning any migration.
- d-045 Schemata is vendored unedited in `sources/dependencies/external/schemata/`. Before wiring or refreshing Schemata.
- d-052 NPC frame times follow what the Original-Helbreath client sources agree on (narrows d-040 for NPCs). Before changing NPC animation timings.
- d-053 Animation frames are skipped only to catch up with real time after a stall. Before changing the animator's update loop.
- d-061 NPC frame times match official 2.20 (narrows d-052). Before changing NPC animation timings.
- d-062 Movement as smooth as possible at every frame rate, vsync on or off. Before changing frame pacing or the limiter.

## d-043 SDL's entity framework on SQLite, three databases, configuration in JSON

- Date: 2026-11-26.
- Quote: "I would also like to adopt SDL's entity framework library but using SQLite. As well as the database layout. gamedata - Dynamic throw away but persisted data generated always if not found / player - accounts/player information items etc... / world - static game data localization tables etc... Then move all of the configuration into a json similar to SDL's but with our configuration."
- Decided: the server's data access moves to Helbreath-SDL's entity framework (schema models, ensure, migrations), backed by SQLite instead of MySQL. Data splits into three databases: `gamedata` (dynamic, disposable but persisted, regenerated when missing), `player` (accounts, characters, items) and `world` (static game data, localization). Server configuration moves to a JSON file shaped like SDL's, holding our settings.
- Addendum, 2026-11-26: "We can also have a logistics database like SDL's but in SQLite format" - a fourth database, `logistics`, as in SDL, on SQLite.
- Recorded in: the database/config task ticket (HH-0142).

## d-044 Database migration rulings (the six questions on HH-0142)

- Date: 2026-11-26.
- Quote: "Go with your proposals on all six database questions".
- Decided:
  1. Schemata models in code define table structure; `sources/database/<kind>/data/` keeps seed data and data migrations. This replaces d-001's one-.sql-per-table source of truth for structure.
  2. The server's `ensure` may create and update databases at startup (additive changes; destructive ones refused outside DEV); `database_gate.h`'s "never creates or alters" is retired.
  3. Operator tables (admins, admin_command_permissions, banned_list and `bannedlist.cfg`) move to `player`; d-017's carry-over ends.
  4. Server configuration is a tracked, commented JSON template plus an untracked local override, replacing d-006's generated file.
  5. `formulas` and `scaling_profiles` go to `world` (content the tools edit); `event_schedule` joins `raid_schedule` in the JSON config; notice texts stay files in `staged/`, copied only when missing; `logistics` gets chat plus the audit channels (player_trade, shop, bank, monster_drops, crafting, upgrades, commands, security), while server, xsocket, events and pvp stay text logs.
  6. `sql_release` is bumped when `player.db` cuts over.
- Amendment, 2026-11-26: "formulas may warrant their own database or external file system", then "External files for formulas". Formulas leave the databases: they live as external files (under `staged/server/formulas/`, loaded by the server). `scaling_profiles` stays in `world` as item 5 says.
- Recorded in: HH-0142; `.claude/design/plans/database-schemata-sqlite.md`.

## d-049 Cut over completely; no switches or parallel paths

- Date: 2026-11-26.
- Quote: "Why is it a switch? Just cut it over completely?" then "Building extra functionality for no reason is not smart".
- Decided: world content comes from world.db only. The compile-time switch, the legacy content read path and the dual-backend reader go; no parallel old/new paths are kept for a migration once the new path is verified.
- Recorded in: HH-0144.

## d-040 Action/reaction overhaul: keep today's feel, take SDL's structure

- Date: 2026-11-26.
- Quote: "We would keep our frame timings" / "This is a short delay to avoid animation canceling, good to adopt though for proper feel" / "So if we keep the feel of the action system today. But adopt the benefits of SDL's?" / "Moving to a well rounded structure instead of what we have now?" / "Outside of that, this plan sounds solid. Lets do it".
- Decided: the action command system is rebuilt as an action/reaction system on the structure in the plan (shared action table, one server pipeline for players and NPCs, typed reactions, a client controller state machine). Today's frame timings and feel stay. SDL's 100 ms post-action hold is adopted.
- Recorded in: `.claude/design/plans/action-system-overhaul.md`; the overhaul task ticket.

## d-042 Player and entity animations get a well-structured, smooth, tweakable system

- Date: 2026-11-26.
- Quote: "And player and entity animations need to become well structured instead of what they are today. We want to make sure we can make everything super smooth and tweakable as needed".
- Decided: player and NPC/entity animation is rebuilt as part of the action overhaul (d-040) into a structured system whose timings and motion can be tuned, and which plays smoothly.
- Recorded in: the animation sub-task of the overhaul task; `.claude/design/plans/action-system-overhaul.md`.

## d-045 Schemata is an external library, vendored

- Date: 2026-11-26.
- Quote: "Schemata should be a external library" / "We should pull in the current state of schemata as a vendor instead of referencing it on my disk".
- Decided: Schemata is kept apart from our code as a vendored external library: an unedited source export of its current state in `sources/dependencies/external/schemata/`, with `refresh.md` recording the commit. The build never references the user's local checkout; archives are built from the vendored copy into `build/schemata/`.
- Recorded in: `sources/dependencies/external/schemata/refresh.md`; HH-0143.

## d-041 Server time sync; the System Menu's General tab shows date, time and server time

- Date: 2026-11-26.
- Quote: "We also want to implement a time sync like SDL's has so the client always sees the server time. And in the general menu we should see a date/time and server time with seconds. Client counts on it's own, but syncs with the server every so often."
- Decided: the client keeps its own running clock of the server's time and re-syncs with the server periodically, as Helbreath-SDL does. The General tab shows the local date and time and the server time, with seconds.
- Recorded in: the time sync ticket.

## d-052 NPC frame times follow the sources' common value

- Date: 2026-11-27.
- Quote: "Compare against 2.20 and the rest of the sources we have in the organization then we can go with what the normal is from those".
- Decided: NPC animation frame times use the value the Original-Helbreath client sources agree on (3.51, 2.20, 3.82, base and community clients; they agree on all 83 move times). The faster move times inherited from the project's base source (`restar = 20`) are replaced. Narrows d-040's "keep our frame timings" for NPC animations.
- Recorded in: HH-0173; table `.claude/metrics/npc-frame-times-by-source.csv` (from `.claude/tools/scripts/npc_frame_table.py`).

## d-053 Animation frames are skipped only to catch up

- Date: 2026-11-27.
- Quote: "Skipping is fine only when catching up to where it should be."
- Decided: the time-based animator plays every frame in normal play; it may advance several frames in one update only to catch up with real time after a stall (frame events of the crossed frames still fire). No other frame skipping.
- Recorded in: `sources/client/animation/animator.cpp` (update loop); HH-0140.

## d-061 NPC frame times match the 2.20 client

- Date: 2026-11-27.
- Quote: "We should match that of 2.20 - as I don't think any of them need updating but we can tweak as needed later."
- Decided: NPC animation frame times (move and the other clips) take the official 2.20 client's values; later tweaks are separate decisions. Narrows d-052.
- Recorded in: HH-0140.

## d-062 Movement is smooth at every frame rate, not only with vsync

- Date: 2026-11-27.
- Quote: "I just tested movement - vsync is much smoother - but it needs to be smooth at all frames - as much as it can be."
- Decided: the HH-0140 acceptance bar is movement as smooth as it can be at any frame rate and frame cap, vsync on or off; vsync alone passing is not enough.
- Recorded in: HH-0140.
