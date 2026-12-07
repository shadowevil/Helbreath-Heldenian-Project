# Decisions: crusade and war units

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-068 The 3.82 NPC content (war units 82-89, spawn entries 34-61, invasion mobs) stays; its lookups are fixed. Before removing 3.82 NPC content.
- d-070 A summoned God's Hand Knight takes the summoner's side. Before changing war-unit sides.
- d-071 Guild-dependent crusade duties wait for the guild rebuild. Before restoring commander or constructor.
- d-072 The 3.82 war units 82-89 stay unsummonable until given a cost. Before enabling a war-unit summon.
- d-085 Crusade duties will require the right guild; the check waits for the guild rebuild. Before changing crusade duty selection.
- d-121 Heldenian: no preparation phase for now, a GM start command, the war's id saved with the character. Before changing Heldenian start or points.
- d-124 World events are started and ended with one GM command, /event. Before adding an event command.
- d-187 btfield's level-20 random spawn entry 53 (YW-Elvine) becomes the Beholder (22), the PM's call on the user's delegation. Before changing random-spawn tables.
- d-188 The crusade town event keeps 3.82's six war units (YW/YY/XB/XW/XY by dice), not 2.20's YB only. Before changing the crusade special mob event.

## d-068 The 3.82 NPC content stays and its lookups are fixed

- Date: 2026-11-28.
- Quote: "Keep all, fix lookups" (answering whether to keep the 3.82-only war units 82-89, the random-spawn entries 34-61 and the crusade invasion mobs XB..YY, all of which fail their NPC config lookup today).
- Decided: these stay. Their lookups are repointed to the right npc_configs rows together with the 2.20 ones.
- Recorded in: HH-0257.

## d-070 God's Hand Knight fights for the summoner's side

- Date: 2026-11-28.
- Quote: "Summoner's side" (answering how GHK and GHKABS, side 2 in the 3.82 config, should work when Aresden summons them).
- Decided: a summoned GHK or GHKABS takes the commander's side, like the other war units.
- Recorded in: HH-0257.

## d-071 Crusade duties that need a guild wait for the guild rebuild

- Date: 2026-11-28.
- Quote: "Leave as is for now guilds are going to be rebuilt." (answering who may take Commander and Constructor duty, and so set the construct location, now that guilds are removed).
- Decided: the guild construct location (HH-0263) and the duty-selection gate are not restored without guilds. They wait for the guild rebuild, and the war-structure summons 36-39 stay disabled until then.
- Recorded in: HH-0263, HH-0264.

## d-072 The 3.82 war units 82-89 stay unsummonable

- Date: 2026-11-28.
- Quote: "Keep disabled for now" (answering what the 3.82 war units 82-89 should cost; they cost 0 even in 3.82, so summoning them was a free exploit).
- Decided: 82-89 stay non-summonable. Their rows stay (Heldenian towers 87 and 89 use them). A cost is decided when crusades are balanced.
- Recorded in: HH-0264.

## d-085 Crusade duties will require the right guild, after the guild rebuild

- Date: 2026-11-29.
- Quote: "Correct guild will still be required but it will need to be deferred until the guild system is recreated" (answering HH-0312: the server accepts any crusade duty, so a forged packet makes a guildless player Commander).
- Decided: the 2.20 guild check on duty selection is restored with the guild rebuild, not before; the saved patch `.claude/scratch/pm/hh0312/war_manager_duty_check.patch` is the starting point. Refines d-071.
- Recorded in: HH-0312.

## d-121 Heldenian start and start points

- Date: 2026-11-30.
- Quotes, each on the stated recommendation: "Recommendation" (the 15-minute preparation phase is left for now); "Recommendation is fine" (a GM start command first, a schedule later); "Recommendation is fine" (the war's id is saved with the character, in the sql_release step of d-100).
- Recorded in: HH-0536, HH-0549, HH-0548, HH-0490.

## d-124 One event command

- Date: 2026-11-30.
- Quote: "The command should be `/event <event name> <any parameters>`".
- Recorded in: HH-0549.

## d-146 Command hall: 3.82 hire links and teleport rows; flag page says 3, limit stays 12

- Date: 2026-12-05.
- Quotes, as chosen answers: "Build both (3.82)" (the command hall's hire links give the 3.82 owner-bound summon scrolls 875-880 for construction points during Heldenian, and its teleport rows send the Heldenian teleport request; both are new 3.82 features under d-055); "Text says 3, keep 12 (2.20)" (the flag page states the real 3 EK cost; the number of flags stays 2.20's 12).
- Recorded in: HH-0442.

## d-187 btfield level-20 random spawn: Beholder, not YW-Elvine

- Date: 2026-12-07.
- Quote: "I don't remember btfield so follow 2.20 and 3.82 and your best judgement" (answering whether `random_mob_generator_level` 20's 5% result 53, YW-Elvine, should be a Beholder, 22, or stay).
- Decided: on the user's delegation, the PM chose the Beholder (22): 53 is a stale id from the 3.82 table renumbering, 2.20 has no war unit there, and a crusade unit outside a crusade fits neither version.
- Recorded in: HH-0696.

## d-188 Crusade town event keeps the 3.82 war units

- Date: 2026-12-07.
- Quote: "Keep 3.82" (answering whether the crusade special mob event on aresden and elvine keeps 3.82's dice over the YW/YY/XB/XW/XY war units or goes back to 2.20's YB-only spawn).
- Decided: the 3.82 version stays as it is in `entity_manager.cpp`.
- Recorded in: HH-0696.
