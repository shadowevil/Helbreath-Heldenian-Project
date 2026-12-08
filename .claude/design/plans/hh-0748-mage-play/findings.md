# HH-0748 findings

Sources: side bot host log `game/bot_server/bots/logs/bot_host.log` from 18:13 (line 1675863) to 20:00 (live file, so counts grew
between runs); side `player.db` read-only for stats, magic skill and known spells; brains for build and intelligence. The INT
split uses end-of-run stats against casts since 18:13 (derived; a few bots crossed INT 50 during the window).

## 1. Why a 50+ INT mage casts Magic Missile

Population (measured): 66 mages, 25 with INT >= 50 (levels 21-26, magic skill median 53). 64 know MM, heal, EB, recall, DS, FB,
great heal, Fire Strike; 2 lack FS. Nobody knows Lightning (43).

Casts 18:13-20:00 (measured): MM 27,357, FB 6,101, EB 3,272 (MM 74% of attack casts). Fire Strike and Lightning: 0 all day.
MM is 62% at dummy or attack_dummy targets (measured at 19:50).

Reasons, high-INT mages, 14,147 MM casts 18:13-20:00:40 (measured; classified in this order, so a row takes only casts the rows
above left):
| reason | casts | share |
|---|---|---|
| intelligence slip (`mistake spell` lines, HH-0688) | 517 | 4% |
| MP under 15 (no Energy Bolt either: a real mana cause) | 777 | 5% |
| caster within 2 tiles of the target: `area_clear` refuses (`bot_magic.cpp:378`) | 8,162 | 58% |
| a neighbour within 2 tiles of the target at pick time (evidence) | 1,260 | 9% |
| unexplained: likely a neighbour at 3 tiles (reach + clearance), a monster that moved, or a player; not measured | 3,431 | 24% |

- All three stronger known attack spells are area spells (magic_type 3, `magic_configs.data.sql` ids 10, 20, 30); MM (id 0) is
  the only spot spell, so `choose_attack_spell(..., false)` at `bot_tasks_hunt.cpp:2239` can only return MM (verified).
- No area cast was released at 2 tiles or less (histogram 3:2648, 4:2503, 5:1981, 6:1646; measured). `cast_distance_min` 2
  (`bot_config.h:285`) puts the caster inside the 2-tile reach by design, and monsters close in; dummies alone gave 7,945 MM
  casts at exactly 2 tiles (measured).
- Fire Strike is never chosen: at the measured cast chance (median 67%) its expected damage 17.6 is below Fire Ball 19.7 for the
  median high-INT mage, and the tie breaks on mana (derived from `bot_magic.cpp:239-242`). FS overtakes FB near level 35 (derived).
- Lightning: cast chance min/median/max 15/28/35% (derived from `cast_chance`, `bot_magic.cpp:102`, the server formula), so
  `next_spell_to_learn` skips it (`bot_magic.cpp:216`). Correct by the 2.20 rules; it opens near level 30.
- Lightning Arrow (37, spot, INT 38, 1,100 gold, circle 4) is not in `learn_order` (`bot_config.h:279`). At the FS cast chance
  it gives 22 x 1.1 x 0.67 = 16 expected damage per cast against MM 4.9 (derived): about 3x for every refused area cast.
- Learning, gold and mana thrift are not the cause (learn log: 65 "learned fire_strike"; MP under 15 only 5%).
- Why so many casts at exactly 2 tiles: dummies took 7,945 of 16,734 MM casts (47%) at 2 tiles where a uniform 2..6 draw of
  `m_cast_distance` (`bot_tasks_hunt.cpp:1435`) predicts 20% (derived). The approach stops as soon as `in_reach` holds
  (`bot_tasks_hunt.cpp:1593`, `:2108-2110`) and a new target is taken from where it stands, so a neighbour dummy a couple of
  tiles away is cast at from there, and monsters walk up to the caster. Probable, unverified: the first task of build step 2.
- `role_of` (`bot_magic.cpp:47-61`) treats only types 1, 3 and 21 as attacks: Lightning Bolt (19), Tremor (22), Chill Wind and
  Ice Strike (23), Earthworm (25), Blizzard (26), Armor Break (28), Earth Shock Wave (30) are never learned or cast. That caps
  the strongest spell from INT 50 up (see build-steps questions).

Attack spells a mage reaches by INT 67 (2.20 rows spot-checked equal to this server; `magic_configs.data.sql`; avg = dice average before MAG; circle
= id/10+1; precast for all = 16 frames x 88 ms = about 1.4 s, `action_def.h:154`, derived):
| id | spell | type | circle | INT | gold | MP | square | spot avg | area avg |
|---|---|---|---|---|---|---|---|---|---|
| 0 | magic missile | spot | 1 | 18 | 100 | 8 | - | 4.5 | - |
| 10 | energy bolt | area | 2 | 24 | 200 | 15 | 5x5 | 6 | 6 |
| 20 | fire ball | area | 3 | 26 | 500 | 27 | 5x5 | 9 | 9 |
| 30 | fire strike | area | 4 | 34 | 1000 | 36 | 5x5 | 12 | 12 |
| 37 | lightning arrow | spot | 4 | 38 | 1100 | 32 | - | 22 | - |
| 47 | triple energy bolt | area | 5 | 45 | 1700 | 40 | 5x5 | 7 | 16.5 |
| 43 | lightning | spot | 5 | 47 | 1700 | 44 | - | 28 | - |
| 60 | energy strike | area, no spot | 7 | 67 | 5000 | 65 | 5x5 | - | 41.5 |

## 2. Why Defense Shield so often

- Rule: once per new target (`m_shield_tried` reset at `bot_tasks_hunt.cpp:1436`), a `protect_chance` 0.6 roll
  (`bot_config.h:330`) casts it when no Protect is up and MP covers it plus 3 cheapest casts (`bot_magic.cpp:308-313`,
  `bot_tasks_hunt.cpp:2221-2226`). No threat test at all.
- Count: 2,751 casts in 107 minutes (measured), 52,000 MP (derived, 19 MP each), the mana of about 1,900 Fire Balls.
- Target at the time (measured at 19:50, 2,671 casts): dummy 1,258 (47%, max damage 0), attack_dummy 488, giant_ant 231,
  rabbit 176, scorpion 111, zombie 92, slime 80, others 235. 75% before targets with max damage 5 or less.
- Effect: Protect 3 adds 40 to the defence ratio against swings only (monster attackers `combat_manager.cpp:2818-2826`, players
  `:2809-2811`); hit = attack / defence, scaled and clamped to the min/max hit ratio (`:2834-2840`; the scale factor not read,
  unverified). Whether a shield ever changed a fight is unverified (no log of hits avoided); it cannot matter against a dummy. Its
  60 s lasts about one minute (`magic_manager.cpp:2103`, last_time x 1000).

## 3. Server facts and the 2.20 baseline

Checked in `.claude/scratch/researcher/hh-220-check/game220.cpp` (2.20 game server) and the 2.20 Magic.cfg
(Original-Helbreath/2.20-Reference, `as-found/servers/2.20-World-Log-Server-Files/game-server-push/Magic.cfg`).
- Cast chance and hit tables match 2.20 (`game220.cpp:20840-20841`, `magic_manager.cpp:484-534`): skill x circle base, + (INT-50)/2,
  level/10 circle penalty; weather lowers it. Hit ratio = skill + (MAG-50) +- circle penalty, vs resist (`magic_manager.cpp:585`).
- Damage: dice x (1 + MAG/330); a wand adds a third (`combat_manager.cpp:866-897`; the bot ignores the wand, all spells alike).
- DamageArea: spot dice on the aimed tile, then area dice on every tile of the (2 v2+1) x (2 v3+1) square, the centre included
  (`magic_manager.cpp:715-739` = `game220.cpp:21879-21905`). The caster can be hit ("caution: you can be hit too" in 2.20); a
  civilian caster appears spared by the civil rule (`combat_manager.cpp:936`; which bots are civilian is unverified), safe attack mode spares it at +40% mana (`:946`,
  `magic_manager.cpp:541-544`). Bots never set safe attack mode (verified: no reference in sources/bot_host).
- Damage move pushes players only, at 50+ damage; monsters stay stacked (`combat_manager.cpp:1090-1116`, verified roughly).
- Fizzle costs no mana (returns at `magic_manager.cpp:139` before the deduction at `:294`).
- Interrupt: any landed swing or damage spell during the precast or a held cast cancels it (`action/reactions.cpp:17-20, 58-67`).
  Not in the 2.20 server (no such code in game220.cpp; 3.82 mechanism, unverified for the 2.20 client).
- Auto-aim snaps the aim to the named target id when within range (`magic_manager.cpp:344-385`): an offset aim must send id 0.
  An area cast at an empty tile passes `player_magic_is_immune_target` (DamageArea falls to `default: return false`,
  `magic_manager.cpp:662-688`, verified).
- Differences from 2.20: release gate 1000 ms here, 100 ms in 2.20 (`magic_manager.cpp:397`, `game220.cpp:20899`); Paralyze 50 s
  vs 15; Mass Fire Strike dice differ (gold -1, unsold); ids 81 meteor_strike and 91 blizzard (in `learn_order`) have no 2.20 row.
- Spells in data a mage can use at INT 47-60 (2.20 rows): Lightning Arrow 37 (spot), Lightning 43 (spot), Triple Energy Bolt 47
  (area, INT 45, circle 5), Energy Strike 60 (area no spot, INT 67). Spot vs area matters for every rule below.
- Mana potion 2d12+10 (avg 23), big 4d8+50 (avg 68) (`world.db items`, measured); prices unverified.
