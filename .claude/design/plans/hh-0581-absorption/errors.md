# HH-0581: errors

Marks: **V** = read at the place named. **D** = derived (calculated from code and rows). **U** = unverified. Nothing was measured in play. `ours` = working tree, gems included. IM = `sources/server/item_manager.cpp`, CM = `sources/server/combat_manager.cpp`, 220 = `.claude/scratch/pm/hg220/Game.cpp`, 382 = `.claude/scratch/game382.cpp`.

## 8. Errors found on the way
- PA attribute on a shield or cape does nothing (IM:3203; bug in 2.20 too, d-069).
- Damage after absorption floors at 0, both originals 1 (CM:3066).
- PA values are spread from 9 upward with the full weight table (IM:4197); 2.20 rolls from 1 and lifts anything under 3 to 3, so 75% of its PA rolls are 9 against our 33%. The other "3-13" attributes have the same fault (D).
- No level limit on rolled values (2.20, 3.82: 7 on generation level 2 and lower).
- Fire Wyvern damage is -10 to -180 (`npc_configs.data.sql:48`), so it deals 0 in melee (CM:2524). 3.82 has 20d18.
- Monster damage is an even spread: about 23% of Abaddon's hits are 300+, where dice give about 0% (D).
- Demon Slayer's bonus sits in an `else if` under "absorbs physical" (CM:3402), so it never fires on a normal Demon (75 magic). In 2.20 it is outside (220:13931).
- Ability 51 compares hit point (1 = body) with equip slot (1 = head) (CM:3124). No item row uses it.
- Short sword critical is +10%, both originals x2 (may be a ruling; not checked).
- `m_add_abs_physical_defense` is reset but never used, as in both originals.
- Skeleton abs 0 here, -20 in the 3.82 file (2.20 not checked).
- Robe (590/591) differs from the 2.20 row: defence 12 (2.20: 2).

**Texts that would become wrong:** Sapphire tooltip "at most 80% each" (`item_name_formatter.cpp:50`) is true today, but says nothing of the shield on top; change it under B, D or E. The PA attribute line (`item_name_formatter.cpp:206`) shows no part or limit and is false on shields and capes. The Emerald line (:48) must stay 80. The server sends no total absorption to the client, and no text showing it was found (D).
