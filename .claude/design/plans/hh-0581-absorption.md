# HH-0581 Physical absorption: what the cap decides

Marks: **V** = read at the place named. **D** = derived (calculated from code and rows). **U** = unverified. Nothing was measured in play. `ours` = working tree, gems included. IM = `sources/server/item_manager.cpp`, CM = `sources/server/combat_manager.cpp`, 220 = `.claude/scratch/pm/hg220/Game.cpp`, 382 = `.claude/scratch/game382.cpp`.

- `hh-0581-absorption/facts.md` - sources, readers and order, differences, what is reachable; read for a number or a place in the code.
- `hh-0581-absorption/examples.md` - hits to kill per set and option; read when weighing an option.
- `hh-0581-absorption/errors.md` - faults found on the way; read before fixing combat or attribute rolls.

## Summary
1. Ordinary armour never reaches 60 on any body part. Knight plate is 42 on the body, Hero plate 48, and Hero plate with a perfect Sapphire 58. For these sets, 60 and 80 play the same.
2. Only three things pass 60: dropped armour with a good Physical Absorption (PA) attribute, the Magic Wand (M.Shield) (+30 body) under heavy armour, and Dark Knight plate, which has no source in our data.
3. The real problem is the shield. It is added after the cap, so 80 + 34 (Merien's Shield) is over 100 and the hit does 0. A cap of 60 still leaves 60 + 34 = 94.
4. The 3.82 bundle's 60 came with much weaker armour (Plate 10 where ours is 40), +1 per Merien level, and one 80 limit on armour + shield + cape. Taking 60 alone is half an update.
5. The bundle's 60 looks like community code (French and "Snoopy" comments, "Equilibrium Project" data), which d-055 says to discard.
6. **Recommendation: keep 80 per part, limit armour + shield together to 90, and let a hit that lands do at least 1.**
7. Why 90: at 80 the Merien's Shield makes body PA worthless, at 60 the gem and PA lose value, and with no total limit a perfect set is immune.
8. 90 is our own number, not the originals' (though absorbing monsters stop at 90 in all three). Minimum 1 is in both originals.
9. Separately, our PA attributes roll about three times as many high values as 2.20. That matters as much as the cap.

## 6. Options
Changing the cap starts with **splitting** `magic_gem::absorption_cap` (`magic_gem.h:39`). It also caps the Emerald (IM:3069) and both gem tooltips, while the magic attribute clamps and the shield cap (CM:3043) are a literal 80. Setting it to 60 would make magic absorption 60 or 80 depending on item order.

| Option | Gear keeps its worth | Fights end | Bosses threaten | Runaway set | Simple text | Code |
|---|---|---|---|---|---|---|
| A. 80 as is | yes | no, at the top | no, at the top | yes, immunity | yes | none |
| B. 60 alone | no | mostly | mostly | 94% left | yes | split constant, tooltip |
| C. 60 + full 3.82 package | yes, in its own economy | yes | yes | no | no | all armour rows, +N, shield, cape, hammer; new content |
| D. 80, total 80, min 1 | no (Merien's Shield) | yes | yes | no | yes | `attack_absorb_player`, tooltip |
| **E. 80, total 90, min 1** | mostly | yes, slow at the top | yes, 10% passes | no | yes | same as D |
| F. Multiply: (1-a)(1-s) | yes | yes | yes | no | no | same place; every shield user takes more: 52 and 24 leave 36%, not 24% |

## 7. Recommendation: E
- **Worth:** E moves ordinary sets by under 6% and leaves room for PA, gem, wand and shield. B and D flatten choices that cost rare drops.
- **Immunity:** the sum is the fault. Best drops + Merien falls from 1920 to 255 hits. B reaches only 325 while also cutting the modest sets that are not a problem.
- **Bosses:** every Abaddon hit gets at least 10% through, up to 40 HP from a 400 hit.
- **Class:** mages reach exactly 60, so no cap option changes them (49 to 51). The gain is for shield warriors. E removes the runaway but not the shield's general advantage (K + gem: 48 hits without, 79 with Tower).
- **Tooltip:** "Each body part at most 80%. Armour and shield together at most 90%."

**Would change my mind:**
- Dark Knight armour becoming obtainable: look again at D.
- PA rolls returned to the 2.20 table: the extreme sets become rarer, but E still stands, because the M.Shield wand needs no roll.
- Shield PA made to work: the total limit becomes necessary.
- Fights already feeling too long: no cap helps, because ordinary sets do not touch it. Shield or armour values would have to move, which is a separate decision.

**Facts do not settle:** 85 against 90; how long real fights last (hit chance, potions, attack speed); how many high-PA items exist on live characters (not looked at).
