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
- d-069 Bugs present in 2.20 too are fixed in our code, not kept as original behaviour. Before keeping a 2.20 quirk.
- d-083 Item prices are the 2.20 prices; a 3.82 price stays only where it is verified correct. Before changing item prices.
- d-084 A fish point that is not on a water tile is removed. Before adding or moving fish points.
- d-086 Crafting gets an overhaul later; the Magin names are Magic. Before changing crafting recipes or gem names.
- d-087 Items that exist only in 3.82 take their 3.82 price. Before pricing an item that is not in the original data.
- d-088 Holiday shop items are on sale only in December. Before adding seasonal or event stock.
- d-184 The barracks upper level limit stays 50, between 2.20's 40 and 3.82's 60. Before changing a barracks level limit.
- d-204 A citizen in the enemy town is force-recalled as in 2.20; 3.82's own-town check that let visitors stay forever is dropped. Before changing the forced recall or war-location timer.
- d-206 Every ground item has its own 5-minute timer, restarted when it is dropped again; then it is gone. Before changing ground items or drops.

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

## d-069 Fix our code; 2.20 bugs are not kept on purpose

- Date: 2026-11-28.
- Quote: "Don't worry about 2.20 only fix out code" (answering whether to keep the 2.20 `CGT-Aresen` typo that stopped Aresden construction kits building cannon towers).
- Decided: a fault that is in the 2.20 code too is fixed in ours, not kept as original behaviour. Aresden kits build cannon towers.
- Recorded in: HH-0257.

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

## d-086 Crafting overhaul deferred; Magin names are Magic

- Date: 2026-11-29.
- Quote: "Crafting needs a good overhaul in general so we might just skip over that for now - however I think MaginDiamong and MaginRuby are supposed to be Magic not Magin. Same with any other versions" (answering HH-0309: what the Magin gem recipes and SuperGreenPotion should make).
- Decided: the recipe outputs are not fixed now; crafting is redone as its own piece of work. Every "Magin" name (MaginDiamond, MaginRuby, the gem comments) reads "Magic".
- Recorded in: HH-0309.

## d-087 Items that exist only in 3.82 take their 3.82 price

- Date: 2026-11-29.
- Quote: "Yes adopt 3.82" (answering HH-0326: 195 items exist only in our data, so 2.20 has no price for them, and 157 sold for 0; give them their old 3.82 prices, keep 0, or rule per group).
- Decided: an item with no original price takes the 3.82 price column. Refines d-083, which covers items that exist in the original data.
- Recorded in: HH-0326.

## d-088 Holiday shop items are on sale only in December

- Date: 2026-11-29.
- Quote: "These should only be enabled when it's December - so we might need a holiday enable/disable on the shop or a script to add/remove them during the times" (answering HH-0325: Santa Costume 770, 771 and Crafting Vessel 1107 are stocked but priced 0).
- Decided: those items are sold only in December, by a seasonal switch on shop stock or a script that adds and removes them. The mechanism is decided in HH-0325.
- Recorded in: HH-0325.

## d-184 Barracks upper level limit stays 50

- Date: 2026-12-06.
- Quote: "I would keep the 50, as it's a natural middle." (told that the 2.20 map files set the barracks upper level limit to 40, the 3.82 community bundle to 60, and our data to 50).
- Decided: the eight barracks maps (arebrk11/12/21/22, elvbrk11/12/21/22) keep upper_level_limit 50 in sources/database/mapinfo, an exception to d-055 that follows neither version.
- Recorded in: decision only (no ticket; no data change).

## d-204 Enemy-town visitors are force-recalled as in 2.20

- Date: 2026-12-09.
- Quote: "Restore 2.20" (answering: restore 2.20's recall for enemy-town visitors, or keep 3.82's behaviour?).
- Decided: a citizen standing in the enemy's town counts down the forced-recall timer and is recalled when it runs out, as the official 2.20 server does (`Game.cpp:4000-4011`: the timer runs unless a crusade is on, or always while in a building). 3.82's check of the own-town flag, which never lets the timer run out for a visitor, is dropped.
- Recorded in: HH-0785 (blocks HH-0779's enemy-town zone probes).

## d-206 Ground items vanish after 5 minutes

- Date: 2026-12-09.
- Quote: "Awesome, then we need to add an individual ground item timer. Reset if picked up and dropped again. This would be a per-item timer. Every item should have a 5 minute timer, after 5 minutes it's gone."
- Decided: every item on the ground has its own timer from the moment it lands. After 5 minutes it is removed. Picking it up and dropping it again starts a new timer. This is new: neither 2.20 nor 3.82 expires ground items (only the 12-per-tile cap), so it is a deliberate departure.
- Recorded in: HH-0793.
