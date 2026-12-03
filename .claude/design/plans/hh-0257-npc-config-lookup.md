# HH-0257: one NPC config lookup instead of lookups by 2.20 name

_Plan, 2026-11-28 (Opus planner, read-only; saved by the PM). The ticket keeps the ask; this file keeps the design._

## Indexing (verified)

- `m_npc_config_list` is indexed by **npc_id**.
- The loader is `load_npc_configs`, `sources/server/db/world_loaders.cpp:166-240`. It reads with `ORDER BY npc_id` and stores each row at `m_npc_config_list[npcId]`.
- All data tables already reference NPCs by npc_id:
  - `map_npcs.npc_config_id`
  - `map_spot_mob_generators.npc_config_id`
  - `summon_thresholds`
  - `npc_shop_mapping`
  - `quest_configs.target_config_id`
- `/spawn` takes an npc_id.
- Nothing in the data references an NPC by name.

## Call sites

There are seven by-name call sites:

| Site | What it looks up |
|---|---|
| `combat_manager.cpp:1549` | guards |
| `war_manager.cpp:219` | crusade structures |
| `war_manager.cpp:492` | construction kits |
| `war_manager.cpp:1158` | war units |
| `war_manager.cpp:1798` | Energy Sphere |
| `item_manager.cpp:6363` | Crop |
| `entity_manager.cpp:3714` | random spawn table |

- **A second lookup style.** `war_manager.cpp:1282` (Heldenian towers) and `:1321` (gates) scan by type. The last match wins, the scan ignores side, and it stops at the first empty slot.
- **Unknown names fail silently.** An unknown name returns -1, and `create_entity` then returns -1 at once (`entity_manager.cpp:146`).

## Ground truth

- **2.20 has no complete NPC.cfg.** The only one is `2.20-Reference/.../game-server-push/Npc.cfg`, an early 30-row file. It does carry the guard rows: Guard-Aresden t21 s1, Guard-Elvine t21 s2, Guard-Neutral t21 s0.
- **Names and type switches** come from 2.20 `Game.cpp`, at 47664-47682, 48085-48115 and 48740-48810.
- **War-unit sides and the XB..YY type order** come from `History/community/3.82-bundle/Server/Core/NPC.cfg`.

| Caller | 2.20 name | Type, side | Our npc_id |
|---|---|---|---|
| combat:1549 | Guard-Aresden / Elvine / Neutral | 21, s1/s2/s0 | 59 / 60 / 61 |
| war | AGT-A/E | 36 | 66 / 67 |
| war | CGT-A/E (2.20 typo `CGT-Aresen`, line 47670) | 37 | 68 / 69 |
| war | MS-A/E | 38 | 70 / 71 |
| war | DT-A/E | 39 | 72 / 73 |
| war | ESG-A/E | 40 | 74 / 75 |
| war | GMG-A/E | 41 | 76 / 77 |
| war | ManaStone | 42, s0 | 78 |
| war | LWB-A/E | 43 | 79 / 80 |
| war | CP-A/E | 51 | 97 / 98 |
| war | GHK, GHKABS (fixed side) | 44 s2, 45 s2 | 81, 82 |
| war | TK, BG (fixed side) | 46 s1, 47 s1 | 83, 84 |
| war, **3.82 only** | Sor / ATK / Elf / DSK / HBT / CT / Bar / AGC | 82..89 | 99..114, in pairs |
| spawn | entries 1-33 (2.20) | by name | 0,3,5,8,10,11,9,13,18,4,12,17,22,14,28,36,37,30,91,92,38,20,31,1,2,15,23,35,21,16,19,24,32 |
| spawn | entries 34-61 (**3.82 only**) | by name | 29,44,46,47,-,25,39,40,42,25,33,26,-,41,43,45,-,48,93..96,85..90 |

- **No match:** Barlog (entry 38) and Giant-Plant (entries 46 and 50). They are also absent from the 3.82 cfg.
- **Data issues, filed separately:**
  - Rows 85-96 are all named 'Catapult', but they are really XB, XW, XY, YB, YW and YY.
  - `map_apocalypse_boss.npc_id = 71` is the Elvine Mana Collector, and no code reads it.

## Design

1. **npc_id is the only key.** Callers index `m_npc_config_list` directly.
2. **One search function:** `int CGame::find_npc_config_id(short npc_type, char side) const`. It returns the row whose type and side match.
   - `side = -1` means the type has exactly one row.
   - None found, or more than one, returns -1 and logs a warning.
   - Used by: the war callers, guards, Crop, Energy Sphere, and the two Heldenian scans.
3. **Fixed-side war units.** Types 42, 44, 45, 46 and 47 are called with side -1. A small `constexpr` table in `war_manager.cpp` marks each war type as sided or fixed.
4. **The spawn table.** (type, side) cannot tell Orc from Orc Mage (both t14 s10), or Dummy from Attack Dummy (both t34).
   - The table drops `name` and gains `config_id` (an npc_id; -1 means skip).
   - Its current `npc_id` field is really the npc_type sent in `Notify::SpawnEvent`. It becomes `notify_type`, with the payload unchanged.
5. **Behaviour that must stay the same:**
   - Guards spawn only on aresden, elvine and default, with no fallback.
   - Crusade structures do not spawn on maps other than aresden and elvine.
   - Heldenian towers pass the tower's own side.
6. **Delete `get_npc_config_id_by_name`.**

## Cycles (Mode 1)

### C1: the function, guards, Crop and Energy Sphere

Files: `game.h`, `game.cpp`, `combat_manager.cpp`, `item_manager.cpp`, `war_manager.cpp` (:1798 only).

Live checks:
- A guard of the right side appears on aresden, elvine and default.
- No guard appears in another town.
- A seed bag plants a crop.
- An Energy Sphere spawns.

### C2: war_manager

Structures, kits, war units, and the tower and gate scans.

Live checks:
- A GM crusade puts the 4 structure types per side, plus the ManaStone, in the log.
- Each of the 4 kits builds on both sides.
- LWB, CP, GHK, TK and BG are summoned for both sides.
- On btfield, Heldenian tower counts match `map_heldenian_towers`.
- On hrampart, the gates take the winner's side.

### C3: the spawn table and the removal

Files: `entity_manager.cpp`, `game.h`, `game.cpp`.

Live checks:
- Generator types 11, 12 and 16 roll Giant Ant, Orc Mage, Scorpion and Amphis, and they appear.
- No reference to the name lookup is left.
- A spawn event still shows the right monster.

## Open questions (user)

1. **3.82-only content (d-055): keep or drop?**
   - war units 82-89;
   - spawn entries 34-61, and the map cases 18-21 that roll them;
   - the crusade invasion mobs YW, YY, XB, XW and XY.
2. **The CGT typo.** Keep the 2.20 behaviour (Aresden kits cannot build cannon towers), or fix it?
3. **GHK and GHKABS** are side 2 in the 3.82 cfg, so Aresden's would join Elvine. Check this live, or decide now?
