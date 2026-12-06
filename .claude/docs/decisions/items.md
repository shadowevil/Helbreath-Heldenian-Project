# Decisions: items

*Split from gameplay-scope.md 2026-11-30 (d-026 size limit). Read before changing what an item use consumes, hero items or capes.*

## Contents

- d-106 A use that does nothing does not use up the item. Before changing item consumption.
- d-111 Hero capes: two tiers for Enemy Kill points, no upgrade. Before changing hero items or cape upgrades.
- d-113 Blonde Ore is mined, Blonde Bar is manufactured. Before changing ores, bars or mining.
- d-114 A Merien stone raises a manufactured bar or coal to 100% purity (3.82). Before changing upgrades of materials.
- d-123 Angelic pendant upgrades are built with 3.82's costs. Before changing pendant upgrades.
- d-127 An overloaded player may sell and trade items away. Before changing a load test.
- d-129 3.82's four magic gems (1081-1084) are added. Before changing gems or crafting recipes 22-25.
- d-131 An item whose use would do nothing stays in the bag. Before changing item consumption.
- d-133 Absorption: 80 per body part, 90 for armour and shield together, a landed hit does at least 1. Before changing absorption or damage taken.
- d-161 Level-up gold and the citizenship level follow 2.20: 100 / 300 gold up to level 20, citizenship at level 5. Before changing level-up rewards or joining a town.
- d-162 Level-up gold is a server.json setting: on/off plus level bands with gold, default 2.20. Before changing level-up rewards or their config.

## d-106 A use that does nothing does not use up the item

- Date: 2026-11-30.
- Quote: "A dye not actually used on an item should be kept. Invalid is not a consumption" (answering the report that a dye pointed at the ground or an empty slot is used up with no effect).
- Decided: an item is consumed only when its use took effect, whatever the originals do.
- Recorded in: HH-0510, HH-0511.

## d-111 Hero capes: two tiers, no upgrade

- Date: 2026-11-30.
- Quote: "400 and 401 are the base capes. 427 and 428 are the higher tier capes - however instead of upgrades. We will just charge more Enemy Kill points. I also want them renamed to `<faction>-Hero's Combatant Cape` no +1".
- Decided: 427 and 428 are bought for more enemy kills than the base capes; no cape upgrade leads to them. Price: "Charge a reasonable amount above the original cape as it's more of a status symbol" (500, chosen by the pm).
- Recorded in: HH-0512.

## d-113 Blonde Ore is mined, Blonde Bar is manufactured

- Date: 2026-11-30.
- Quote: "Blonde bar should not be minable - but manufactured. Blonde Ore is minable".
- Decided: item 507 (mined, stacks) is named "Blonde Ore" and drawn with its own ore icon (display 157); 505 stays "Blonde Bar" and comes only from manufacture.
- Recorded in: HH-0527.

## d-114 A Merien stone raises a manufactured bar or coal to 100% purity

- Date: 2026-11-30.
- Quote: asked whether to add 3.82's Merien stone upgrade of bars and coals to 100% purity (d-055): "Yes, add it".
- Added 2026-11-30: "However the purity should live on the items created game data not as a secondary item. So duplicates could theoretically be removed".
- Recorded in: HH-0532.

## d-123 Angelic pendant upgrades

- Date: 2026-11-30.
- Quote: asked whether to build them now with 3.82's costs (2 to 20 points a step): "Sure". Before: "I think 2-20 points a step sounds more reasonable to me."
- Recorded in: HH-0530.

## d-127 Overloaded players may sell and trade items away

- Date: 2026-11-30.
- Quote: asked "Let overloaded players sell and trade items away?" (recommended: allow a sale or trade that makes the player lighter): "Yes, allow it".
- Added 2026-11-30: "They can trade away but cannot receive more items".
- Decided: an overloaded player may sell, when the sale makes them lighter, and may give in a trade, but receives nothing in it.
- Recorded in: HH-0564.

## d-129 The four magic gems of 3.82 are added

- Date: 2026-11-30.
- Quote: asked what to do with crafting recipes 22-25, after being told what they make in 3.82: "Add the 4 gems".
- Decided: Magic Diamond, Ruby, Emerald and Sapphire (3.82 items 1081-1084) exist and are crafted by recipes 22-25 as in 3.82. The rest of crafting stays deferred (d-086).
- Quote (tooltip, same day): "But what they do needs to be on the item itself not a guess work".
- Decided: each gem's own tooltip states its effect in plain words with the real numbers of that gem, even where 3.82's tooltip does not.
- Recorded in: HH-0567.

## d-131 An item whose use would do nothing stays in the bag

- Date: 2026-11-30.
- Quote: asked whether an item should stay when using it would do nothing (a potion at full, a manual or scroll with no effect, a dye of the same colour): "Yes".
- Recorded in: HH-0511.

## d-133 Physical absorption: 80 per part, 90 in total, at least 1 damage

- Date: 2026-12-01.
- Quotes: on 80 or 60 per part: "It depends on a lot more factors than just a cap. We have to look at every thing that uses or effects it"; "It ultimately comes down to what makes the most sense." After the audit, to building a total of 90 with at least 1 damage per hit (recommended): "Yes".
- Decided: each body part stays capped at 80; armour and shield together absorb at most 90; a hit that lands does at least 1 damage. 90 is our own number, taken for what makes sense in play, not from d-055.
- Recorded in: HH-0581; plan `hh-0581-absorption.md`.

## d-161 Level-up gold and citizenship level follow 2.20

- Date: 2026-12-06.
- Quotes: "Gold should be 100 gold per level up until 20, as if we check with 2.2"; "Joining a town should require level 19+ as by 2.20 (unless you can verify otherwise)".
- Decided: both follow the 2.20 server as read in Original-Helbreath/2.20-Game-Server-Source Game.cpp: a level-up gives 100 gold at levels up to 5 and 300 at levels 6-20 (none above), replacing our 100000; citizenship needs level 5 (`m_iLevel < 5` refuses, line 27560), which ours already matched, so it stays. 3.82 has the same values.
- Recorded in: HH-0659.

## d-162 Level-up gold is a server setting

- Date: 2026-12-06.
- Quote: "Regarding the gold, you can add it in as a server setting. With an enable/disable option"; "Maybe an array of level and gold reward in the json?"; "That way it's configurable up to whatever level. Default using 2.20".
- Decided: server.json carries the level-up gold reward with an enabled switch and an array of level bands and gold amounts, configurable to any level; the default is 2.20's (100 gold up to level 5, 300 at levels 6-20, none above).
- Recorded in: HH-0659.
