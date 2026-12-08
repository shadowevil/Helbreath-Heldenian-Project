# HH-0748 design: mage play

All new constants live in bots.json `magic` (d-167) unless named otherwise; server rules stay in code. Defaults are proposals
(unverified until a live run). Intelligence uses the one slider (d-182, the brief says d-174) through `wits` (slips, grow, count);
no per-aspect intelligence keys.

## 1. Learning order (by circle)

`learn_order` {0, 1, 12, 10, 23, 20, 13, 21, 28, 37, 30, 43, 47, 60, 74} (proposed): add Lightning Arrow 37 before Fire Strike,
Triple Energy Bolt 47 after Lightning; drop 81 and 91 pending the user (3.82-only rows, d-055; 91 is IceLinear, which `role_of`
never treats as attack). `min_cast_chance` stays 0.4: it is what keeps Lightning out at level 25, which the 2.20 formula justifies.

## 2. Spell choice per situation

- Single target (nothing else in the area square): best spot or area spell by casts to kill, as now, but ties go to the higher
  expected damage while the mana cover (MP + potions over the kill cost) is at least `thrift_below_cover` 1.5; under it, the
  cheaper spell (mana thrift only when mana is short).
- Group: an area spell is scored by the expected damage over every monster in its square, each capped at its HP left:
  spot dice on the aimed tile plus area dice per monster, times cast and hit chance. It wins over the best single-target spell
  when its total exceeds that by `area_min_gain` 1.3, or when `area_min_targets` 3 monsters stand in the square.
- Fleeing or out-of-square target: a spot spell (Lightning Arrow, Lightning, else MM); no area chase.
- Geometry (the 53% cause): an area cast keeps the caster outside the reach (reach + 1, derived from the spell, no key). Too
  close, it first takes a step back (the precast step-back, `precast_step_back_max`); if it cannot, it aims at an offset tile
  in the target direction at reach + 1 from itself that still holds the target in the square, sent with target id 0 (the server
  snaps an id; an empty-tile area cast passes the immune check, verified). New key `area_cast_distance_min` 3 (the reach + 1 floor
  for area casts); `cast_distance_min` 2 stays for spot casts.
- Clearance: players and monsters another player is fighting (the HH-0740 contest test) stay a veto with
  `area_clearance_tiles`; other monsters stop being a veto and count as targets only while their summed best hits stay under
  `pack.disengage_min_threat_share` of max HP (outside a pit, splash must not pull a pack into the break-off and the HH-0730
  bad-end count); above it they stay a veto (this replaces the monster half of `area_clear`,
  `bot_tasks_hunt.cpp:2234-2239`). `area_spells` stays the master switch.

## 3. The pit tactic

A mage on a spot whose prey stands in groups pulls several monsters and fires area spells on the clump, the way players do.
- Entry (all must hold): a group of `pit_min_group` 3 or more within `pit_group_radius_tiles` 4 of one tile, no player within
  `crowd_radius_tiles`; HP at least `pit_min_hp_share` 0.8; health potions at least `pit_min_health_potions` 3; MP plus mana
  potions pay `pit_min_area_casts` 4 area casts; knows an area spell whose single cast kills or nearly kills (expected damage at
  least `pit_kill_share` 0.5 of the group kind average HP); the group threat (sum of best hits) under `pit_max_threat_share` 0.6 of
  max HP. A caution term: `pit_max_pack` = `pit_max_pack_base` 6 - `pit_max_pack_per_caution` 3 x caution, never under
  `pit_max_pack_min` 2.
- Shield first: a Defense Shield (section 4) before the pull when hitters are in the group.
- Pull: tag the nearest edge monster with the cheapest spot spell, or walk to `pit_tag_tiles` 5 of the group so its search range
  brings it; up to `pit_max_pack` come.
- Gather and gap (rests on two unverified facts, checked first in step 5: that a running bot outruns the monsters enough to
  open the gap, since `closing_tiles_per_second` 1.5 is a setting and not a measured NPC speed; and that a ready cast can be held
  while re-aiming, since `spell_caster::update_ready` releases at a fixed time today, `bot_magic.cpp:589-607`, and the server
  expiry of a held cast is unread): it walks back along its approach in a straight line while they follow (they bunch behind it); when the nearest
  is at least `pit_gap_tiles` 4 tiles off (about 1.4 s of precast at 1.5 tiles/s plus one, derived), it stops, precasts, holds,
  re-aims at the tile covering the most monsters at reach + 1 or more, and releases when the square holds `area_min_targets` or
  the nearest would arrive within the release (the HH-0739 `precast_threat` test). Then it steps back again: kite-cast loop.
- Bail: HP under `pit_bail_hp_share` 0.45 with the foreseen burst (HH-0702 keys) or adjacent attackers at `pit_bail_adjacent` 3;
  MP short of one area cast with no mana potion; `pit_bail_interrupts` 2 casts cut off in a row; box-in.
  A bail is the existing disengage walk and counts a pack break-off (HH-0730 bad ends, HH-0736 `leave_cooldown_pack_ms`).
- Overrides while a pit is on (named so the build lifts them deliberately): `pack.edge_weight` (it wants the middle of a group),
  `pack.disengage_base`/`per_caution`/`min_threat_share` (replaced by the pit bail), `max_adjacent_*` back-off (replaced by the gap
  rule), the monster half of `area_clear`. Not overridden: `hunt.leash_tiles`, `contest_tiles`, `crowd_players`, the escape.
- Spot ranking (`bot_spots.cpp:244`, single-target `spell_fighter`): a spot of grouped prey gets the pit rate, the area kill rate
  times expected targets (`pit_min_group`, capped by the spot density), so mages seek pits (HH-0729 gate unchanged).

## 4. Buff policy

Defense Shield only when it serves the fight: no `protect_chance` roll per target. Cast when (a) a pit pull with hitters starts,
or (b) monsters that can hit (max damage over 0) are attacking or closing and their best hits sum to at least
`shield_threat_share` 0.15 of max HP, and (c) the fight is expected to last at least `shield_min_fight_seconds` 8, and (d) MP
keeps `protect_mp_reserve_casts` 3. Never before a target with max damage 0 or one that dies in one cast. Recast only when it
lapses under the same test. Great Defense Shield (44) by the same rule when known (`known_spell` already takes the highest id).
Protection From Magic (33) against monster casters: a question for the user (not in `learn_order`).

## 5. Interaction with existing systems

- HH-0739: the gap rule feeds `precast_threat`; offset aim and step-back use `precast_step_back_max`, `kite_tiles`.
- HH-0740: contest and crowd tests stay hard; a pit never starts within `crowd_radius_tiles` of another player.
- HH-0736: leave holds apply after a bail; a pit target is not reacquired within `leave_cooldown_pack_ms`.
- HH-0728: a pit needs mana in hand; out of MP with no potion the `wait_for_mana` / `mana_wait_max_seconds` 30 rule applies, and
  no pit starts within `pit_retry_seconds` 60 of a bail.
- HH-0729: spot gate and prey gate unchanged; deaths in a pit count against the spot as now.
- HH-0718: Staminar Recovery keeps priority out of fights; no stamina cast during a pit.

## 6. Intelligence (one slider)

Slips through `wits`, no new keys: a dull mage releases with fewer monsters stacked (`wits::count` under `area_min_targets`), aims
at the target id instead of the best tile, lets the gap fall short (interrupts), bails late (as the pack back-off slip does),
and keeps the old habit of a shield without threat now and then. The pit itself is gated by the same slider: a slip skips a pit chance it
would have taken (`wits::slips`), so a new player rarely pits; no threshold key (d-182 forbids per-aspect settings).
