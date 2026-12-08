# HH-0748 mage play (index)

Design for d-195 ("mages cast their strongest spells and pull packs for area casts"; buffs only when useful).
Researcher, 2026-12-07. Code cited as file:line in the working tree of 2026-12-07 (sources/bot_host is being edited
under HH-0718, so line numbers there can drift). Every number is marked measured, derived or unverified.

- `hh-0748-mage-play/findings.md` - why a 50+ INT mage casts Magic Missile and why Defense Shield is cast so often, with counts; the 2.20 baseline and where this server differs. Read first.
- `hh-0748-mage-play/design.md` - the mage play as a whole: learning, spell choice per situation, the pit tactic, buff policy, interaction with existing systems, intelligence, every bots.json key with its default. Read before building any step.
- `hh-0748-mage-play/build-steps.md` - the work split into ticket-sized steps with done-when and live checks, and the open questions for the user. Read when filing or building.

## Summary

- Learning, gold and mana thrift are not the cause. 64 of 66 mages know Fire Strike (measured); none can learn Lightning yet because its cast chance is 15-35% at levels 21-26 (derived), under `magic.min_cast_chance` 0.4.
- Magic Missile is the only single-target spell the mages know; Energy Bolt, Fire Ball and Fire Strike are all area spells (magic_type 3). Every area refusal therefore falls back to Magic Missile.
- Of the high-INT mages Magic Missile casts (14,147, measured), 58% were refused area casts because the caster stood within 2 tiles of the target (the self-hit guard), 9% had a neighbour near the target at pick time, 24% are unexplained (likely a neighbour at 3 tiles; not measured), 5% had MP under 15, 4% were intelligence slips.
- Defense Shield is a 60% roll at every new target with no threat test; about two thirds were cast before dummy fights, half against a monster that deals 0 damage (measured).
- Fix order: learn Lightning Arrow (a 2.20 single-target spell, about 3x Magic Missile), fix area geometry, count area targets, threat-triggered shields, then the pit tactic.
