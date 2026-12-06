# decisions: Versioning, build proof and databases

*Sidecar of `.claude/docs/decisions.md` (top index, scope rule and entry format live there; the Contents block below lists every entry). Each entry is a settled user ruling with the user's exact quote.*

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-001 SDL versioning adopted in full; `sources/database/` is the source of truth. Before version or database work.
- d-002 Clock-skew window exchange stays. Before touching the login proof.
- d-008 Old versioning files removed. Before reintroducing a counter or INI.
- d-017 Operator-state tables preserved; now in `player.db` (d-044), generator gone. Before changing `build_databases.py`.
- d-018 Build tools may run read-only git. Before adding git calls to a build tool.
- d-019 Clock-skew retry: a skew-refused login gets the server window and retries once. Before changing login retry.
- d-020 Game-port gate bypass closed: versioned enter-game, same address and password. Before changing the game-port gate.
- d-173 protocol_version 20 to 21 for /online and the chat GM tag (HH-0676). Before another protocol bump or changing those messages.

## d-001 Adopt SDL's versioning and a SQL source directory

- Date: 2026-11-23.
- Quote: "Every bit of SDL's versioning needs to be adopted - we should have a single source of truth SQL directory with every table having a sql file with it's structure and a side car file with it's prepopulated data".
- Decided: Helbreath-SDL's versioning standard is adopted in full, and `sources/database/` is the single source of truth for the databases, one `.sql` and one `.data.sql` per table.
- Recorded in: CLAUDE.md "Versioning"; `.claude/docs/versioning.md` and its sidecars; `sources/database/README.md`.


- Superseded in part by d-044 (2026-11-26, HH-0142 database migration).
## d-002 The clock-skew window exchange stays

- Date: 2026-11-23.
- Quote: "Every bit" (from d-001); the user ruled that this means the build proof keeps SDL's clock-skew window exchange.
- Decided: the build proof keeps the clock-skew window exchange.
- Recorded in: `.claude/docs/versioning/standards.md`, `.claude/docs/versioning/build-proof.md`.

## d-008 Old versioning files are removed

- Date: 2026-11-23.
- Quote: "Clean up any leftover old versioning files as well".
- Decided: the INI-based version system and its build counters are removed, not kept alongside the new one.
- Recorded in: CLAUDE.md "Versioning"; `.claude/docs/versioning.md`.

## d-017 Operator-state tables are preserved across rebuilds

- Date: 2026-11-23.
- Quote (selected answer): "Operator state, preserved".
- Decided: `admins`, `banned_list` and `admin_command_permissions` keep their schema in the SQL directory, and their rows are carried over from the live DB on each rebuild.
- Recorded in: `sources/database/README.md`; `build_databases.py` (`OPERATOR_TABLES`).
- Note (2026-11-27, HH-0149): the `.db` generator and `OPERATOR_TABLES` are gone; `build_databases.py` now
  only writes world content back into `sources/database/`. The three tables live in `player.db` (d-044), which
  no script rebuilds, so their rows are kept by construction.


- Superseded in part by d-044 (2026-11-26, HH-0142 database migration).
## d-018 Build tools may run read-only git

- Date: 2026-11-23.
- Quote (selected answer): "Allow read-only git in build tools".
- Decided: build generators (the Build ID generator) run read-only git during a build.
- Recorded in: CLAUDE.md "Workflow"; `.claude/docs/versioning/build-id.md`.

## d-019 The build proof keeps the clock-skew retry

- Date: 2026-11-23.
- Quote (selected answer): "Add the skew exchange".
- Decided: a login refused only for clock skew gets a clock-skew reply carrying the server window, and the client retries once with that offset.
- Recorded in: `.claude/docs/versioning/build-proof.md`.

## d-020 The game-port gate bypass is closed

- Date: 2026-11-23.
- Quote (selected answer): "Fix it".
- Decided: the game port admits a player only after a versioned enter-game from the same address with the same password.
- Recorded in: `.claude/docs/versioning/build-proof.md`.

## d-173 protocol_version 21: /online and the chat GM tag

- Date: 2026-12-06.
- Quote: "Yes, bump to 21 (Recommended)" (asked whether to bump protocol_version once for the new /online list message and the GM flag added to chat messages, HH-0676).
- Decided: protocol_version goes from 20 to 21 once, covering the new OnlineList notify and the GM-tag flag on the chat relay; client and server are rebuilt together. No release is bumped.
- Recorded in: HH-0676.
