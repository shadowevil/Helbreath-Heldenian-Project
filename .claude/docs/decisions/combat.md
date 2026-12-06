# Decisions: combat and rolls

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-134 An attack always uses and trains the skill of the weapon it was made with. Before changing weapon skills, equipping or taking off a weapon.
- d-135 A strength pendant's strength counts for the swing speed of the worn weapon. Before changing swing speed or pendants.
- d-136 Dice are even: a stated chance is the real chance on Windows and Linux. Before changing a random roll.
- d-169 PvP rules match 2.20. Before changing PK, jail, PvP drops, town protection, hunters or crusade rewards.
- d-170 "2.20" PvP means the USA region build; Civilians (2.20 hunters) get 2.20's spell immunities; opt-in PvP players are Combatants. Before applying d-169 to jail, drops, town protection or hunters.

## d-134 An attack always uses and trains the skill of the weapon it was made with

- Date: 2026-12-01.
- Quote: asked whether a bow should set its own skill when equipped: "Bows don't have skills except for a skill level which is gained by using. So what do you mean here? Now if you're talking about having a bow equipped and then switching to a sword, the skill gained would be bow - then yes because the attack should reflect what was used to attack with always. And that is what is used to up the skill level".
- Decided: the skill level an attack uses, and the one it raises, is that of the weapon the attack was made with, always; no skill of an earlier weapon stays.
- Added 2026-12-01: "Skill calculation and determination should be at the moment of damage output or swing. So holding onto the said skill equipped should just be metadata not deterministic data". Decided: the skill is determined from the weapon at the swing or the damage; a stored "current weapon skill" decides nothing.
- Added 2026-12-01, on a weapon swapped between swing and damage: "Weapons should only be able to be swapped after the calculation of the swing. I.e. the return animation". Decided: no weapon goes on or off from the start of a swing until that swing is calculated; from then on (the return animation) it may. Asked whether a swap asked for too early waits and happens as the return animation starts, while forced removals (a broken weapon) stay immediate: "Correct that way it still feels relatively instant".
- Changed 2026-12-01 (replaces the return animation as the moment): "Instead of being too complicated we can just do it once the animation has finalized". Decided: a swap asked for during a swing waits and happens when the swing animation has ended; forced removals stay immediate.
- Recorded in: HH-0594.

## d-135 A strength pendant's strength counts for the worn weapon's swing speed

- Date: 2026-12-01.
- Quote: "Yes the strength pendant should up the swing delay because if I have full swing at 130, but I have 128 but I have a strength pendant on which gives me +2 str - then I should be doing full swing."
- Decided: the swing speed follows the strength with the pendant, also when the pendant is put on or taken off while the weapon is worn. A departure from 3.82, which sets it at equip only.
- Recorded in: HH-0594.

## d-136 Dice are even

- Date: 2026-12-01.
- Quote: asked whether to fix the uneven dice on Windows, where a stated 30% upgrade succeeds about 36% of the time, and told a fix lowers drops and upgrades to their stated chances: "Sure".
- Decided: every random roll is even on both platforms, so a stated chance is the real one. A departure from 2.20's `rand() % range`.
- Recorded in: HH-0588.

## d-169 PvP rules match 2.20

- Date: 2026-12-06.
- Quote: "Match 2.20 on all" (answering HH-0673: six PvP rules where the server differs from official 2.20).
- Decided: the server matches official 2.20 on all six: killing an innocent traveller counts a PK; jail after a PK applies anywhere; a player's death drops only what 2.20's filter allows; same-side protection inside the own town as in 2.20; hunter (non-PK) protection only as 2.20 has it (removed if 2.20 has none, after verifying); crusade kill rewards back to 2.20 values.
- Recorded in: HH-0673.

## d-170 The USA region build is "2.20" for PvP; Civilians get 2.20 immunities

- Date: 2026-12-06.
- Quote: "USA (Recommended)" (asked which region build of 2.20 counts for jail, PvP drops and same-side town protection, after the shipped GlobalDef.h was found set to DEF_CHINESE and the jail-anywhere, drop-filter and town-protection rules exist only under DEF_KOREA or DEF_USA). And: "Yes, match 2.20 (Recommended)" (asked whether hunters get 2.20's immunities to spell poison, freeze and invisibility removal). Terms: "We call those Civilians and opt-in pvp Combantants": the project's name for 2.20's hunter mode (m_bIsHunter, arehunter/elvhunter, m_is_player_civil in our code) is Civilian; a citizen who stays in PvP is a Combatant.
- Decided: d-169 is applied as the DEF_USA build: jail only for a PK on a map of the attacker's own town (by side, covering every such map); no drop filter (a death drops as before); same-side protection inside the own town on (DEF_SAMESIDETOWNPROTECT). DEF_MAXLEVEL150 does not apply (d-163 keeps 180). Civilians get the 2.20 immunities to poison, ice freeze (player and NPC) and invisibility removal, and 2.20's support-spell rules for Civilians. Refines d-169.
- Recorded in: HH-0673.
