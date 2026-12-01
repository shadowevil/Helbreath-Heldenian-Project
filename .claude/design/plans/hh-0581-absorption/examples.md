# HH-0581: examples

Marks: **V** = read at the place named. **D** = derived (calculated from code and rows). **U** = unverified. Nothing was measured in play. `ours` = working tree, gems included. IM = `sources/server/item_manager.cpp`, CM = `sources/server/combat_manager.cpp`, 220 = `.claude/scratch/pm/hg220/Game.cpp`, 382 = `.claude/scratch/game382.cpp`.

## 5. Worked examples (D)
By hand, Abaddon hit of 200 on the body, Knight + Sapphire (52) + Tower (24): 104 + 48 absorbed, 48 taken at 60 and at 80. Plate PA 21 + Sapphire (71): at 80, 142+48 = 190, **10 taken**; at 60, 120+48 = 168, **32 taken**. Merien's Shield (34) at 80: 142+68 = 210, **0 taken**; at 60: 120+68 = 188, **12 taken**.

Average landed hits to kill, formula run over 20,000 rolls, HP 980 and VIT 200 (mage row HP 630, VIT 100, both assumed), STR 200, parry 100%. Before absorption: Knight Flameberge +7 with Berserk 34, Giant Battle Hammer +7 critical at level 140 70, Abaddon 199. Format: Flameberge / hammer / Abaddon. Not included: misses, potions, regeneration, combo.

| Set + shield | 80 (now) | 60 | 80, total 80, min 1 | **80, total 90, min 1** |
|---|---|---|---|---|
| None | 29/14/5 | same | same | same |
| Knight + gem, no shield | 48/23/8 | same | same | same |
| Knight + Tower | 60/30/11 | same | 62/31/11 | 62/31/11 |
| Knight + gem + Tower | 76/38/14 | same | 79/39/14 | 79/39/14 |
| Knight + gem + Merien | 102/53/19 | same | 98/49/17 | 108/54/19 |
| Hero + gem + Tower | 86/44/16 | same | 87/43/15 | 90/45/16 |
| Hero robe + wand + gem + Tower (mage) | 49/26/10 | same | 48/25/9 | 51/27/10 |
| Hero plate + wand + gem + Tower | 124/62/22 | 89/45/16 | 87/43/15 | 102/51/18 |
| Plate PA 21 + gem + Tower | 101/52/19 | 85/43/16 | 84/42/15 | 98/49/17 |
| Plate PA 21 + gem + Merien | 147/75/27 | 121/63/23 | 98/49/17 | 118/59/21 |
| Best drops + gem + Tower | 787/438/165 | 154/81/30 | 136/68/24 | 233/120/43 |
| Best drops + gem + Merien | 1920/1111/436 | 325/188/74 | 136/68/24 | 255/132/48 |

(The small rises under a total limit come from truncating once instead of twice.) Share of damage taken against Abaddon = 4.9 / hits (Knight + Tower about 45%).

**Where a cap makes a source worthless:**
- 60: plate with PA 21 is already 61, so the Sapphire adds 0 to it. On Knight plate the wand gives 18 of its 30, and 8 once a Sapphire is worn. Boots PA is mostly lost.
- Total 80 with Merien's Shield: everything past 46 on the body is lost. Knight + gem equals plate PA 21 (98 = 98).
- Total 90 with Merien's Shield: lost past 56, so PA still gains on the other parts (108 to 118).
