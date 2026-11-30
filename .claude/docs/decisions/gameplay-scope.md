# Decisions: gameplay scope against 3.82

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-054 The 3.82 chat commands the server never registered (incl. manual Heldenian start) stay out. Before restoring a 3.82 chat command.
- d-055 Baseline is official 2.20; 3.82 where it updates a 2.20 mechanism; a whole new 3.82 feature is evaluated by the user first. Before porting an original formula or rule.
- d-056 Haste is not an original spell and is removed. Before adding a speed-up status or spell.
- d-057 The Ice GBH (item 766) is not an original item; not added. Before adding a freeze weapon.
- d-058 Activated weapon abilities work on players only, as in 2.20. Before changing weapon special abilities.
- d-059 Monsters casting Blizzard pay the mana and deal its damage. Before changing NPC magic.
- d-060 No elemental damage system; one general magic resist, poison and freeze only. Before adding element damage or resist.
- d-065 Observer mode removed until it is rebuilt properly as its own feature. Before adding a spectator camera.
- d-068 The 3.82 NPC content (war units 82-89, spawn entries 34-61, invasion mobs) stays; its lookups are fixed. Before removing 3.82 NPC content.
- d-069 Bugs present in 2.20 too are fixed in our code, not kept as original behaviour. Before keeping a 2.20 quirk.
- d-070 A summoned God's Hand Knight takes the summoner's side. Before changing war-unit sides.
- d-071 Guild-dependent crusade duties wait for the guild rebuild. Before restoring commander or constructor.
- d-072 The 3.82 war units 82-89 stay unsummonable until given a cost. Before enabling a war-unit summon.
- d-083 Item prices are the 2.20 prices; a 3.82 price stays only where it is verified correct. Before changing item prices.
- d-084 A fish point that is not on a water tile is removed. Before adding or moving fish points.
- d-085 Crusade duties will require the right guild; the check waits for the guild rebuild. Before changing crusade duty selection.
- d-086 Crafting gets an overhaul later; the Magin names are Magic. Before changing crafting recipes or gem names.

## d-054 The 3.82 chat commands the server never registered stay out

- Date: 2026-11-27.
- Question: restore the 3.82 chat commands whose server handlers were found uncalled and removed (HH-0222): /join, /fi (connection check), /setpf and /pf (profiles), the reputation commands (/rep+, /rep-), the summon commands (/hold, /free, /tgt) and the manual Heldenian start, or leave them out.
- Quote: "Leave them out".
- Decided: they are not restored; the in-game help no longer lists them. A ticket that only exists to serve one of them is wont_do.
- Recorded in: HH-0219, HH-0222.

## d-055 Original game behaviour comes from the official 2.20 sources, never the community bundle

- Date: 2026-11-27.
- Context: ports made that day cited `History/community/3.82-bundle` in the Original-Helbreath org, which the org itself labels "Community and private-server material (not official)" (a 2020 private-server zip). It added an elemental damage system and a different ice-resist formula the original game never had. The user asked: "Where did the elemental system come from? Pretty sure the original game only had basic element effects, poison, freeze..."; offered to strip the community-only changes and re-check against 2.20, the user answered: "Yes, use 2.20".
- Refined the same day: "The rule of thumb I would say is if we compare 2.20 and 3.82 and it looks like it was updated from 2.20 in anyway - then we can use 3.82 - but if it's a whole new feature, we will want to evaluate before implementing".
- Decided: the baseline is the official 2.20 sources in the Original-Helbreath org (e.g. `2.20-Game-Server-Source`). Compare each mechanism with the 3.82 bundle: where 3.82 updates something 2.20 already has (a formula, values, durations), use 3.82; where 3.82 adds a whole new feature 2.20 does not have, do not implement it until the user has evaluated it (a ticket in user_review). Private-server code beyond that bundle is never a reference.
- Recorded in: HH-0215, HH-0224, HH-0225, HH-0226; refines d-015.
- Restated 2026-11-29: "So as long as we are remembering that we are trying to take the core values of what Helbreath was in 2.20 - adopt what is sensible updates in 3.82 and beyond. Discard any what maybe community code. And align ourselves closer to what Helbreath original was with modern C++ code". Same rule. It adds that sensible updates may come from 3.82 and later official versions, that anything that may be community code is discarded, and that the goal is the original game's behaviour in modern C++.

## d-056 Haste is not an original spell and is removed

- Date: 2026-11-27.
- Quote: "Also haste is not an original spell so if it still exists we need to remove it".
- Decided: the Haste spell (magic 78, magic type 45) and the haste status it sets are removed from client, server, shared code and the world data; action timing has no haste term.
- Recorded in: HH-0233.

## d-057 The Ice GBH (item 766) is not an original item

- Date: 2026-11-27.
- Quote: "Not a real item, user made from custom sources."
- Decided: no Ice GBH and no freeze-on-every-hit weapon; item 766 is not added.
- Recorded in: HH-0230.

## d-058 Activated weapon abilities work on players only

- Date: 2026-11-27.
- Quote: "Only players not monsters."
- Decided: activated weapon special abilities (ice, Xelima, Medusa and the rest) apply to player targets only, as in 2.20; the 3.82 extension to monsters is not added.
- Recorded in: HH-0231.

## d-059 Monsters cast the ice line spell (Blizzard) for real

- Date: 2026-11-27.
- Quote: "I would say add it and monster pays the mana and deals damage."
- Decided: an NPC that picks the ice line spell (magic type 26, e.g. the Wyvern) pays the mana and the spell deals its damage, ported from the 3.82 bundle.
- Recorded in: HH-0232.

## d-060 No elemental damage system

- Date: 2026-11-27.
- Quote: "No we can leave it gone - Helbreath only had Poison and freezing effects and a general magic resist which covered all magic damage."
- Decided: the 3.82 elemental damage system (air, earth, fire, water add-damage from wands and add-effects) stays out; magic damage is covered by the one general magic resist; the only element effects are poison and freeze.
- Recorded in: HH-0224, HH-0227.

## d-065 Observer mode is removed until it is rebuilt properly

- Date: 2026-11-27.
- Quote: "We can actually remove observer mode - I will eventually want to add it in but correctly" (asked after a review found the leftover observer camera kept a sub-pixel offset; on "Unless you think it's complete already?", it was not: the 2.20 admin /setobservermode toggle is gone, so nothing can turn it on).
- Decided: the leftover observer mode is taken out of the client and the server. A correct observer mode is a later feature, designed fresh.
- Recorded in: HH-0246.

## d-068 The 3.82 NPC content stays and its lookups are fixed

- Date: 2026-11-28.
- Quote: "Keep all, fix lookups" (answering whether to keep the 3.82-only war units 82-89, the random-spawn entries 34-61 and the crusade invasion mobs XB..YY, all of which fail their NPC config lookup today).
- Decided: these stay. Their lookups are repointed to the right npc_configs rows together with the 2.20 ones.
- Recorded in: HH-0257.

## d-069 Fix our code; 2.20 bugs are not kept on purpose

- Date: 2026-11-28.
- Quote: "Don't worry about 2.20 only fix out code" (answering whether to keep the 2.20 `CGT-Aresen` typo that stopped Aresden construction kits building cannon towers).
- Decided: a fault that is in the 2.20 code too is fixed in ours, not kept as original behaviour. Aresden kits build cannon towers.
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

## d-083 Item prices are restored to 2.20

- Date: 2026-11-29.
- Quote: "Restore 2.20 prices as I presume the 3.82 prices will be wrong unless you can verify that they might be correct." (answering HH-0315: fish and 340 other items had sell_price 0, and 346 items differed from the old price column).
- Decided: item prices come from the 2.20 item data; a 3.82 price is kept only where it can be verified correct.
- Recorded in: HH-0315.

## d-084 Fish points not on water are removed

- Date: 2026-11-29.
- Quote: "if it's not a water tile, then remove the entry" (answering HH-0316: the elvine and aresden town fish points sit on the pond tile 367, which is not fishing water).
- Decided: a fish point whose tile is not fishing water is removed from the data rather than moved or made water.
- Recorded in: HH-0316.

## d-085 Crusade duties will require the right guild, after the guild rebuild

- Date: 2026-11-29.
- Quote: "Correct guild will still be required but it will need to be deferred until the guild system is recreated" (answering HH-0312: the server accepts any crusade duty, so a forged packet makes a guildless player Commander).
- Decided: the 2.20 guild check on duty selection is restored with the guild rebuild, not before; the saved patch `.claude/scratch/pm/hh0312/war_manager_duty_check.patch` is the starting point. Refines d-071.
- Recorded in: HH-0312.

## d-086 Crafting overhaul deferred; Magin names are Magic

- Date: 2026-11-29.
- Quote: "Crafting needs a good overhaul in general so we might just skip over that for now - however I think MaginDiamong and MaginRuby are supposed to be Magic not Magin. Same with any other versions" (answering HH-0309: what the Magin gem recipes and SuperGreenPotion should make).
- Decided: the recipe outputs are not fixed now; crafting is redone as its own piece of work. Every "Magin" name (MaginDiamond, MaginRuby, the gem comments) reads "Magic".
- Recorded in: HH-0309.
