# HH-0581: facts

Marks: **V** = read at the place named. **D** = derived (calculated from code and rows). **U** = unverified. Nothing was measured in play. `ours` = working tree, gems included. IM = `sources/server/item_manager.cpp`, CM = `sources/server/combat_manager.cpp`, 220 = `.claude/scratch/pm/hg220/Game.cpp`, 382 = `.claude/scratch/game382.cpp`.

## 1. Sources
| Source | Ours | 2.20 | 3.82 bundle |
|---|---|---|---|
| Armour value 2, added to its own slot | IM:3220 V | 220:35755 V | 382:35925-36102 V |
| Legs | Leggings + Boots, summed at the hit, CM:3004 V | same, 220:13192 V | leggings, boots or both, 382:61971-62021 V |
| Shield | 2/3 of defence: Tower 24, Merien 34. IM:3217 V | same, 220:35751 V | own value (21, 30), 382:35906 V |
| Merien +N | durability only, no PA, IM:5570-5660 V | no PA, 220:35751-35755 V | +1 PA each, armour, shield, cape V |
| PA attribute | 9-39, IM:3203, 4316 V | x3, 220:35734 V | x3, 382:35893 V |
| PA on a shield | written to a slot nobody reads V | same V | works, 382:35891 V |
| Cape | never read V | never read V | counts from behind, 382:62045 V |
| M.Shield wand (259) | +30 body, IM:2992 V | same, 220:35529 V | same, 382:35453 V |
| Sapphire | C/10, four parts, IM:3073 V | none V | same, 382:35602 V |
| Manufactured completion | defence ratio only V | U | defence ratio only V |
| Class bonus | none | none | Knight +10 against monsters, 382:62057 V |
| Robe bonus against hammers | none | none | half of body or arms, 382:62069 V |

- **No effect on physical absorption in ours** (D, from every write to the field): level, skills, angels, spells, guild, crusade, Heldenian. The Hero set gives the wearer hit and damage only (CM, `m_hero_armour_bonus`). Santa suit (full body) gives water absorption only.
- **Acts elsewhere:** Defense Shield adds 40 or 100 defence ratio, so fewer hits land. VIT subtracts 0 to VIT/10-1 before absorption. Shield skill is the parry chance (100 = always). Berserk doubles damage first. Armor Break removes durability, not absorption (CM:1950). Hold, poison and Protection From Magic do not read it.
- **Not checked:** potions beyond the field search, 2.20 Hero bonus, individual spells in `magic_manager`.
- **Monsters:** negative `abs_damage` absorbs physical. No row of ours is negative. Only "absorbing" specials have it: 21-80, limit 90 (`entity_manager.cpp:4118-4125` V; same in both originals). The player cap never touches monsters.
- **Magic absorption** is a separate number capped at 80 in all three (IM:2977, 3069, 3211; 382:35413, 35597, 35790, 35900).

## 2. Readers and order
Only `attack_absorb_player` (CM:2980) reads it, for melee, bow, dash, critical and monster blows alike. Spells, fields, poison and spikes never read it (D).

Order (V): dice + bonus; STR; Hero +5; Kloness; critical; dash; hit chance; Berserk x2; +N damage; close-range bow half; VIT; minimum 1 (players) or 0 (monsters); combo; arena, Heldenian or crusade multiplier; Righteous; **part roll, armour, shield**; activated abilities; lucky save; armour wear; poison; HP.
- Parts: body 49.99%, legs 25%, arms 15%, head 10.01%. Same roll in all three.
- Ours and 2.20: armour % and shield % are each taken from the same damage, truncated, and subtracted together. No limit on the sum.
- 3.82: adds the percentages, stops at 80, truncates once.
- Floor after absorption: ours **0** (CM:3066); 2.20 **1** (220:13263); 3.82 **1** (382:62080).
- Reduced damage also decides knockback (40+, 60 in the arena), cast interruption, vampiric healing and critical charges. Armour wear and hammer stripping use durability, not absorption.

## 3. Differences around it
| | Ours | 2.20 | 3.82 |
|---|---|---|---|
| Cap: part / shield / total | 80 / 80 / none | 80 / 80 / none | 60 / 60 / 80 (Knight bonus part limit 80) |
| Plate / Knight plate | 40 / 42 | 40 / 42 | 10 / 20 |
| Full-Helm / Plate Leggings / Hauberk | 20 / 20 / 10 | same | 8 / 8 / 6 |
| Hero plate / Hero hauberk | 48 / 15 | no row | 40 / 25 |
| PA share of secondary rolls | 4% | 4% (220:45448) | 3% |
| PA 21+ within a PA roll | 15% | 5% | about 5% |
| PA limit on low-level drops | none | 21 (220:45479) | 21 |
| Monster damage | even spread min-max (CM:2526) | NdM dice (220:12533) | dice (382:61375) |
| Hit bonus | +50 | +50 (U) | +25 (382:61159) |
| Max HP | 2 per level | 2 (220:42334) | 1.5 (382:43305) |
| Short sword critical | +10% | x2 (220:12471) | x2 (382:61314) |
| Axe/hammer critical, small targets | +20% | +20% | +10% |
| Hammer | no effect on PA | none | armour PA x3/4, shield PA x5/4 (382:62066) |

- **The 60 package:** weak armour rows, +1 PA per Merien level, shield own values and PA, cape, total 80, minimum 1, Knight +10, hammer rule. 3.82 Knight set +7 with Tower at +7 takes 50% of damage; our Knight set with Tower takes 45% (D).
- Of 3.82 armour, only some rows approach 60: Hero 40 and Drow 45 plus N plus PA.

## 4. What is reachable (ours)
Attributes are rolled only on monster drops (one caller, `entity_manager.cpp:2785` V). A dropped armour piece has PA with chance 40% x 4% = 1.6%; PA 21+ 0.24% (D). Shop, manufactured and Hero pieces never have it. Merien plate never has it (type 25). Knight and Hero pieces do not drop.

| Set | Body | Legs | Arms | Head | Passes 60 / 80 |
|---|---|---|---|---|---|
| Low: leather, chain hose, hauberk, helm | 10 | 10 | 10 | 10 | no / no |
| Chain mail + Full-Helm | 32 | 10 | 10 | 20 | no / no |
| Plate (shop, manufactured) | 40 | 20 | 10 | 20 | no / no |
| Knight, level 70-85 | 42 | 22 | 12 | 22 | no / no |
| Merien plate, rest Knight | 45 | 22 | 12 | 22 | no / no |
| Hero warrior | 48 | 25 | 15 | 24 | no / no |
| Hero robe, cap | 20 | 25 | 15 | 15 | no / no |
| Any above + Sapphire C100 | +10 | +10 | +10 | +10 | no (Hero 58) |
| Hero robe + wand + Sapphire | 60 | 35 | 25 | 25 | exactly 60 / no |
| Knight plate + wand | 72 | 22 | 12 | 22 | body / no |
| Hero plate + wand + Sapphire | 88 | 35 | 25 | 34 | body / body |
| Plate PA 21 + Sapphire | 71 | 32 | 22 | 32 | body / no |
| Best drops + Sapphire | 89 | 99 | 59 | 73 | body, legs, head / body, legs |
| Dark Knight + Sapphire | 65 | 38 | 28 | 37 | body / no |

Boots add 1. Best legs = Chain Hose 10+39, boots 1+39, gem 10. Arms never reach 60. No drop, shop, build or code grant was found for Dark Knight armour, so its availability is U (GM or old characters). Level bands follow item level requirements.
