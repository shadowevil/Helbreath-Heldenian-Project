# Decisions: item data

*Split from items.md 2026-12-01 (d-026 size limit). Read before changing item rows: names, +N, weights, requirements.*

## Contents

- d-117 Items carry no baked +N: the value is data on the item instance. Before adding or naming an item with +N.
- d-118 Berserk wands 861 and 862: +25% spell damage on every spell. Before changing a wand's damage.
- d-122 Dark Mage Magic Staff: one item (732, no W), 714 removed, weapons have no gender. Before adding a gendered weapon.
- d-132 LLF is dropped. Before changing 290, 291, 292 or level requirements.
- d-137 Item weights that differ from 3.82 are decided case by case. Before changing an item's weight.
- d-138 Item stat requirements as six stat-id and value pairs, apart from the weight. Before changing item requirements or weights.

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

## d-132 LLF is dropped

- Date: 2026-11-30.
- Quote: "Honestly I would drop LLF all together unless it is it's only item of it - then just drop the name and based on other item stats give it a level".
- Decided: no item is "(LLF)" or free of a level because of it. An LLF item with a normal version becomes the normal version; one without loses the tag and gets a level from its relatives. Replaces "the three (LLF) names stay and Flameberge (LLF) is its own item" under d-117.
- Added 2026-11-30, on owned LLF items and the better Golden Axe: "This game does not have players so none issue - and the getting better is fine". No conversion of owned items is needed.
- PM's reading: 292 Golden Axe (LLF) is removed and becomes 74 Golden Axe (level 60); 291 becomes "Magic Wand (MS30)", level 60 (MS10 40, MS20 50); 290 becomes a Flameberge with +3, level 80 (+1 60, +2 70).
- Recorded in: HH-0550.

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
- Added 2026-12-01: on naming the weight column for its unit, such as `weight_milli_stones`: "that naming is fine as well"; on Light lowering the strength requirement too, as today: "Makes sense to me."; on pendant stats counting toward every requirement: "Yes".
- Recorded in: the item requirements ticket.
