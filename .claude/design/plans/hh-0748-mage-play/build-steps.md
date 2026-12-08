# HH-0748 build steps

Each step is one ticket (sub-task of HH-0748), one Mode 1 cycle, built through `build_slot.py`, reviewed, then checked live on the
side server (bot support, d-175). Live checks read `bot_host.log` cast lines; "high-INT" = INT 50 or more. Baselines are the
18:13-20:00 measurements in findings.md.

1. **Learn Lightning Arrow; damage tie-break.** `learn_order` gains 37 (and 47); ties in `best_attack_spell` go to damage while
   cover >= `thrift_below_cover`. Done when: checks pass for the new order and tie rule. Live: high-INT mages learn 37 within a
   session; their MM share falls from 74% to under 30%; `casts lightning_arrow` appears.
2. **Area geometry.** First confirm why 47% of dummy MM casts were at exactly 2 tiles (findings section 1). Then
   `area_cast_distance_min` 3; step back before an area cast inside reach; offset aim with id 0
   when no step is possible. Done when: checks cover the offset tile and the self-reach rule. Live: zero area casts at 2 tiles or
   less, MM casts at 2 tiles or less down 80% from 7,032 per 107 min, no self-damage lines.
3. **Area target count.** Monster half of `area_clear` becomes a count; players and contested monsters stay a veto; area spell
   scored over all monsters in the square (`area_min_gain`, `area_min_targets`); cast line logs "N in area". Live: a share of FB/EB
   casts with N >= 2; no area damage to players or to monsters another player fights; pack break-offs, bad ends and mage deaths
   per hour not above the step 2 run (splash must not pull packs outside a pit).
4. **Shield by threat.** Replace the `protect_chance` roll with the section 4 trigger (`shield_threat_share`,
   `shield_min_fight_seconds`). Live: no shield before a 0-damage target; shields per mage-hour down at least 70% from 2,751 per
   107 min; mage deaths per hour not higher than the baseline run.
5. **Pit tactic, part A: gather and kite-cast loop.** Entry tests, tag, walk back, gap, precast-hold-reaim, release, repeat; the
   pack overrides while it runs. First task: measure NPC closing speed against a running bot, and whether a precast can be
   held and re-aimed (server expiry); if either fails, the gap rule is redesigned before building. Live: logged pits with area casts hitting 3+ monsters (the HH-0748 done-when).
6. **Pit tactic, part B: risk gating and bail.** HP, potions, MP, caution and the bail rules; break-off and leave-hold wiring.
   Live: bails logged with a reason; deaths in pits per hour within 1.5x the non-pit rate.
   Gates step 5 left for this step (step 5 review): no pit entered or kept while poisoned; none without health potions (the entry
   placeholder `pit_entry_ok` in `bot_pit.h` checks none yet); a hitter that is not a pit member ends or bails the pit, since
   `on_hit_idle` is not called in phase pit.
7. **Spot ranking for pits.** `bot_spots.cpp:244` scores grouped prey at the pit rate. Live: mages choose grouped spots; exp per
   hour for high-INT mages above the baseline run (measured from progress csv).
8. **Intelligence slips for pits.** Fewer stacked, id aim, short gap, late bail, habit shield, skipped pit, all through `wits`.
   Live: bots under 0.4 intelligence log pit mistakes and pit less; bots over 0.8 rarely.

Order: 1, 2 and 4 are independent; 3 needs 2; 5-8 build on 2 and 3. 1 and 2 remove most of the Magic Missile share.

## Questions for the user

1. Ids 81 (meteor_strike) and 91 (blizzard) are in `learn_order` but have no 2.20 row (d-055: new 3.82 features need your
   evaluation). Drop them, or keep them? (91 is never learned today: its type is not treated as an attack.)
2. Training dummies: 62% of MM casts and about two thirds of the shields were at dummy or attack_dummy (55 HP, up to 182 exp,
   0-3 damage). Should bots train on dummies at all past the first levels?
3. Add Protection From Magic (33) for monster casters, and Triple Energy Bolt (47)?
4. Spell types the bot never treats as attacks (Lightning Bolt, Chill Wind, Ice Strike, Tremor and others, findings section 1):
   add them to the bot later (a new step per type), or keep the mage to spot and area spells?
5. Risk level: are the proposed pit defaults (enter at 80% HP with 3 potions, bail at 45%) the risk you want, or bolder?
