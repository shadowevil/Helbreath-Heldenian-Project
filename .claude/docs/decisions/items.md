# Decisions: items

*Split from gameplay-scope.md 2026-11-30 (d-026 size limit). Read before changing what an item use consumes, hero items or capes.*

## Contents

- d-106 A use that does nothing does not use up the item. Before changing item consumption.
- d-111 Hero capes: two tiers for Enemy Kill points, no upgrade. Before changing hero items or cape upgrades.
- d-113 Blonde Ore is mined, Blonde Bar is manufactured. Before changing ores, bars or mining.
- d-114 A Merien stone raises a manufactured bar or coal to 100% purity (3.82). Before changing upgrades of materials.
- d-117 Items carry no baked +N: the value is data on the item instance. Before adding or naming an item with +N.
- d-118 Berserk wands 861 and 862: +25% spell damage on every spell. Before changing a wand's damage.
- d-122 Dark Mage Magic Staff: one item (732, no W), 714 removed, weapons have no gender. Before adding a gendered weapon.
- d-123 Angelic pendant upgrades are built with 3.82's costs. Before changing pendant upgrades.
- d-127 An overloaded player may sell and trade items away. Before changing a load test.
- d-129 3.82's four magic gems (1081-1084) are added. Before changing gems or crafting recipes 22-25.
- d-131 An item whose use would do nothing stays in the bag. Before changing item consumption.
- d-132 LLF is dropped. Before changing 290, 291, 292 or level requirements.
- d-133 Absorption: 80 per body part, 90 for armour and shield together, a landed hit does at least 1. Before changing absorption or damage taken.
- d-137 Item weights that differ from 3.82 are decided case by case. Before changing an item's weight.
- d-138 Item stat requirements as six stat-id and value pairs, apart from the weight. Before changing item requirements or weights.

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

## d-117 Items have no baked +N values

- Date: 2026-11-30.
- Quote: "Items should not be baked with +N values - they should be derived by data and a data value on the instanced item data".
- Decided: no item row carries a +N of its own (Dagger +1, Long Sword +2); the +N comes from data and a value on the item instance. The rows that have one today are moved.
- Added 2026-11-30, where the level, durability and price of each +N go (a separate table was proposed): "Why not stick it on the gamedata item table, holds all item information".
- Added 2026-11-30, "That is fine" to each: 3.82's chance of level/3 that a failed stone destroys the item; a stone stops at 7 in total; a +N the item is made with adds no magic damage; fishing's Dagger +2 becomes a Dagger with +2. Flameberge +3 (LLF) included: "Yes, but we also need to know what LLF means".
- Added 2026-11-30, "Yes" to the plan as put: damage, level and success chance count every +N, the built-in one too, and manufactured items stop at 7 in total; wands, shields and armour use the same level/3 rule; Dagger+2 is level 70, durability 800, price 400; the odd old numbers stay, except Sabre +2, which gets a 9-sided die; protocol 7 with the one sql_release step; the three (LLF) names stay and Flameberge (LLF) is its own item.
- Recorded in: HH-0550, HH-0534.

## d-118 Berserk wands give +25% spell damage

- Date: 2026-11-30.
- Quote: "Yes Berserk wands should give +25% spell damage for all spells."
- Decided: 861 and 862 give +25% on all spells (3.82's halved bonus for some spells is not taken).
- Recorded in: HH-0540.

## d-122 One Dark Mage Magic Staff

- Date: 2026-11-30.
- Quote: "I am not sure why Dark Mage Magic Staff has a (W) variant - weapons are not gender specific. We should drop the W, drop the +1 melee on 732 and remove 714".
- Decided: 732 is "Dark Mage Magic Staff" without its +1 melee bonus; 714 is removed and becomes 732 where a player has one.
- Added 2026-11-30: "Drop the +1 melee on 738 increase mana save to 30%" (Dark Mage Magic Wand, 28% before).
- Added 2026-11-30: 732 and 738 keep their +20% spell damage ("Yes"); 732 takes over 714's upgrade to 738 at +11 ("Yes").
- Recorded in: HH-0540, HH-0533.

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

## d-132 LLF is dropped

- Date: 2026-11-30.
- Quote: "Honestly I would drop LLF all together unless it is it's only item of it - then just drop the name and based on other item stats give it a level".
- Decided: no item is "(LLF)" or free of a level because of it. An LLF item with a normal version becomes the normal version; one without loses the tag and gets a level from its relatives. Replaces "the three (LLF) names stay and Flameberge (LLF) is its own item" under d-117.
- Added 2026-11-30, on owned LLF items and the better Golden Axe: "This game does not have players so none issue - and the getting better is fine". No conversion of owned items is needed.
- PM's reading: 292 Golden Axe (LLF) is removed and becomes 74 Golden Axe (level 60); 291 becomes "Magic Wand (MS30)", level 60 (MS10 40, MS20 50); 290 becomes a Flameberge with +3, level 80 (+1 60, +2 70).
- Recorded in: HH-0550.

## d-133 Physical absorption: 80 per part, 90 in total, at least 1 damage

- Date: 2026-12-01.
- Quotes: on 80 or 60 per part: "It depends on a lot more factors than just a cap. We have to look at every thing that uses or effects it"; "It ultimately comes down to what makes the most sense." After the audit, to building a total of 90 with at least 1 damage per hit (recommended): "Yes".
- Decided: each body part stays capped at 80; armour and shield together absorb at most 90; a hit that lands does at least 1 damage. 90 is our own number, taken for what makes sense in play, not from d-055.
- Recorded in: HH-0581; plan `hh-0581-absorption.md`.

## d-137 Item weights that differ from 3.82 are decided case by case

- Date: 2026-12-01.
- Quote: on six weights that are not ten times 3.82's: "Would be a case by case basis and how the weights compare to other similar items."
- Decided: no weight follows 3.82 wholesale; each item is judged against similar items.
- Recorded in: HH-0590.

## d-138 Item requirements: six pairs of stat id and value, weight apart

- Date: 2026-12-01.
- Quote: on separate requirement columns per stat, with the weight kept: "Instead of giving explicit columns for each stat, incase they change, we can do 6 column pairs one stat id and one stat value - that way it's not hard coded to a specific set of stats. I would say the weight is fine as well".
- Decided: an item's requirements are up to six pairs of stat id and value; the weight stays its own column and no longer decides the strength needed.
- Added 2026-12-01: "Level will never go away - gender would just be a 1 or 2 or 0 or 1. And for stat value would be whatever is under the configured base would be represented as nothing. 10 or above would show up as real requirements". Decided: level and gender keep their own columns; a stat value below the configured base stat (10) is no requirement and is not shown, from the base up it is one and is shown.
- Open: whether Light lowers the strength requirement too, and whether pendant stats count toward every requirement.
- Recorded in: the item requirements ticket.
