# HH-0432 caps cache: inventory and design (index)

*Assessed 2026-11-30 (HH-0434, d-099), read-only, by reading code only: nothing was built or run. file:line is HEAD b2ad1acd; commits since then (to f576426a) touch docs and tickets only by their subject lines. Dirty files (HH-0390 bank, HH-0424 game.cpp split) were read at HEAD, overlap noted per row.*

## Contents

- `hh-0432-caps-cache/server-data.md` - verdict 1: the values to move to the limits or Balance cache, with both sides' file:line, what differs, and whether the server re-checks. Read before moving any value.
- `hh-0432-caps-cache/bounds-and-client.md` - verdicts 2 and 3: real protocol/array bounds (stay constexpr) and client look/UI (stays client). Read before deciding a constant is a cap.
- `hh-0432-caps-cache/current-cache.md` - how the eight caches work today and their faults. Read before touching config cache code.
- `hh-0432-caps-cache/design.md` - each design question answered. Read before implementing.
- `hh-0432-caps-cache/tickets.md` - migration order, user questions, unverified list. Read when filing.

## Evidence tags

- **V** verified: both cited places read. **D** derived: worked out from what was read (arithmetic, widths, ordering). **U** unverified. An untagged row is V at sweep time; the rows in the worst-duplicates table were mostly re-read line by line at the end (not S7's client lines, S30 slots, S13's init_data lines beyond the cap, S31).
- Paths: `c/` = sources/client, `s/` = sources/server, `d/` = sources/dependencies/shared.

## Worst duplicates (both sides can differ today)

| # | Value | Client | Server | Effect | Row |
|---|---|---|---|---|---|
| 1 | Stat cap | config `max_stat_value` (200), c/dialog_box_level_up_setting.cpp:69-84 | `CharPointLimit` 1000, s/player_progression.cpp:209-224 | the server does not enforce its own cap; a modified client passes it until relog | S2 |
| 2 | Bank slots | config cap, and `>= max - 1` | MaxBankItems only, s/item_manager.cpp:1638 | cap is client-side only at HEAD (HH-0390 fixes) | S7 |
| 3 | Level-up gain | 3, c/dialog_box_change_stats_majestic.cpp:15 | 3 for the test, config for the price, s/player_progression.cpp:123,129 | any gain but 3 breaks majestic; **gain 0 is an integer division by zero** | S6 |
| 4 | Catapult cost | drawn at 5000, clicked at 1500, c/dialog_box_commander.cpp:191,248,591,650 | 1500 | greyed out yet buyable | S11 |
| 5 | Shop price | floor price/2 - 1, CHR below 10 raises it | floor cost/2 + 1, discount never below 0 | wrong price shown | S20 |
| 6 | Safe-mode mana | x1.4 everywhere, c/magic_casting_system.cpp:75 | x1.4 outside fight zones, s/magic_manager.cpp:601-604 | client refuses a cast the server allows | S24 |
| 7 | Storm blade reach | 3 | 4 | one tile lost | S26 |
| 8 | Equip weight | weight/1000 truncated | weight > STR*1000 | client offers what the server refuses | S28 |
| 9 | Party size | 9 slots | 100 | a 10th member has no slot | S30 |
| 10 | Summon cap | text 12000 | 12000 and config 30000 | the server disagrees with itself | S13 |
| 11 | War points on the wire | int16 | int32, default contribution cap 200000 | wraps above 32767 at the default config | S9 |
| 12 | Recipes | shipped bitemcfg.txt | world.db builditem_configs | stale after any edit | S31 |

## Counts

Rows, not individual literals; one row may hold a table.

| Verdict | Rows |
|---|---|
| 1a. Server data to cache: limits 26, Balance 4, recipes 1 | 31 |
| 1b. Server data duplicated, but another remedy: delete (S8, S12), widen (S9), name the bound (S21), base data (S27, S38), text (S39), nothing (S23) | 8 |
| 2. Real protocol or array bound, stays constexpr (B rows) | 18 |
| 3. Client look or UI, stays client (C rows) | 15 |

Already cached and needing nothing: item, magic, skill, NPC, map name, Balance formulas, colour palette and attribute type values.

## Recommended design

1. One ninth cache, `limits`: a single self-describing blob of named entries (int, int list, record list), read into a typed `game_limits` struct; one shared registry drives writer, reader and bounds.
2. Formulas (shop price, upgrade cost, cast chance, mana cost) join the existing Balance cache; recipes get their own cache (HH-0435). The eight caches stay.
3. Sent whole at login, hash checked on enter world and resent on mismatch, kept on disk in the existing format. One protocol bump turns the positional hash and flag fields into an id list; later keys and caches need none.
4. A reload builds, validates and swaps a whole new table on each side, never clears first; open dialogs read live, and only the few that hold a derived value react.
5. Compiled bounds stay constexpr and limit the config keys: the server refuses a cap above its bound, and the server re-checks every cached value (holes closed first).
