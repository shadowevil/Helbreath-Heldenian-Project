# Authority audit: inventory

*Sidecar of `../hh-0432-authority.md`; lines are of HEAD `b2ad1acd`.*

## 1. Method and ranks

Each request was followed from `S/msg_dispatch.cpp` or `S/client_common_handler.cpp` to the code that acts on it.
**V** = verified by reading, the file:line is the evidence. **D** = derived (read, but the outcome is reasoned). **U** = unverified.
"2.20 same" means the 2.20 server was read and does the same; that makes the fix a deliberate 2.20-bug fix (d-069), not a restoration.

- **Critical**: kill or rob another player, or make value, at will. **High**: a decisive advantage in PvP or the economy.
- **Medium**: a real advantage, limited by place, time or cost. **Low**: small, cosmetic, or a missing second line of defence.

Common shape of the holes: `dispatch` in `client_common_handler.cpp` refuses dead and uninitialised players, but top-level message ids do not pass through it, so each of those handlers needs its own tests. "The NPC dialog is the only way to send this" is not a check.

## 2. Inventory by subsystem

Who decides: **S** server, **C** client, **B** both (the server repeats the client's test). "Should" is S unless noted.

| Decision | Today | What the server checks | A modified client gains | Should / change |
|---|---|---|---|---|
| Walk, run, speed | S | Own position, tile free, server-clock budget, SP for run, map bounds | Nothing (time_ms is ignored) | S, done |
| Hold (paralysis) on steps | S | `action_pipeline.cpp:441,514` | Nothing on steps; swings L1 | S, ask |
| Confusion (reversed steps) | C | Nothing | Immunity | A7 |
| Attack cadence | S | Budget 900 ms burst, 95% cost | Nothing | S, done |
| Attack type, critical, reach | S | Weapon class, mastery, count, reach table | Bow only: A1 | S, A1 |
| Attack direction | C | Nothing | Half of the target's defence: A2 | S, A2 |
| Attack target | S | Owner of the tile on the server's map | Nothing | S, done |
| Hit, damage, absorption | S | Dice and stats on the server | Silence: A8. Prefix poison: A9 | S |
| Being knocked back | C | Only that a claimed step was sent by the server | Refuse to move: A6 | S, A6 |
| Cast start and release | S | Precast, hands, INT, mastery, mana, zone, view range | 340 ms cast: A10 | S, tune |
| Magic resist | S | Direction is not used in the ratio | Nothing (`combat_manager.cpp:1363`) | S, done |
| Item use | S | Slot, owner, 100 ms (d-076) | Nothing; aimed items A13 | S |
| Equip | S | Level, stats, gender, slot, unique owner; recheck each 10 s | 10 s window: L2 | S |
| Pick up | S | Own tile only | Nothing | S, done |
| Drop, give | S | Own tile; give needs the target in view | Whole view instead of 1-2 tiles: L3 | S |
| Trade | S | Offer locks, slots, counts, target in view at open | Opened without consent: A16 | S |
| Shop price and stock | S | NPC on the map, stock list, quantity, gold | NPC anywhere on the map: L4 | S |
| Sell, repair | S | Shop map; repair-all re-quoted | L4 | S |
| Bank | S | Inside a warehouse (d-074), slot, count | Nothing | S, done |
| Alchemy, crafting, slates | B | Recipe, owned parts, skill, pace | No tool: A15 | S, A15 |
| Manufacture | B | Recipe, skill, pace | Free materials: A3; no tool: A15 | S, A3 |
| Fishing | B | Water tile, fish within 2 of the aimed tile | Any distance: A14 | S, A14 |
| Mining | B | Axe/pick, mineral on the tile | Any distance: A14 | S, A14 |
| Farming | B | Skill, seed, tile | Any distance: A13 | S, A13 |
| Item upgrade | S | Slot, stone, points, confirm re-check | Anywhere: L5 | S |
| Quests | S | NPC in view; level, side, contribution | Late accept: A12; reroll: L6 | S |
| Level-up, majestic stats | S | Arithmetic, caps, totals | Full heal: A11 | S |
| Skill use, study, training | S | Mastery, tool, INT, gold | No cooldown: L7; anywhere: L5 | S |
| Party | S | Both sides of the handshake | Invite spam: L8 | S |
| Guild | stub | Nothing acts (d-071) | Nothing | With the rebuild |
| Crusade duty | S | In a crusade, 1..3, joined | Commander duty: HH-0312 | S, blocked |
| War unit summon | S | Crusade, joined, points, type | Any duty: A17 | S, A17 |
| Construction kit, flag | B | Duty 2, spacing; side, spacing | Any tile of the map: A13 | S, A13 |
| Teleport by tile, list, charged | S | Token, level, gold, location | No NPC, no damage lock: A18 | S |
| Recall | S | 10 s after damage | Nothing | S, done |
| Respawn, resurrection answer | B | Dead; offer flag | Late answer: A19; no delay: L9 | S, A19 |
| Logout | C | Nothing | Instant escape: A4 | S, A4 |
| Chat | B | Own name, channel, mute, level, SP | No pacing: A20 | S, A20 |
| GM commands | S | Admin account, character, IP, level, GM mode | Nothing | S, done |
| Tester menu | none | Nothing (d-073) | Everything while compiled in | Settled, 9 |
| Character creation | B | Name, class, six stats and total | Look bytes: A21 | S, A21 |
| Character delete | S | Password, ownership | While online: A22 | S, A22 |
| Login, enter game | S | Version, proof (Release), password, one-time entry by account, character, IP, password | Nothing beyond HH-0372 | S, done |
| Admin identity | S | Account, name and fixed IP | First login fixes the IP: L10 | S |
| Time, regen, hunger, buffs, timers | S | Server clock only | Nothing | S, done |
| Light, weather | S state, C draw | Not enforceable | Sees in the dark | C by nature |
| Who is in view | S | 12 x 9 tiles, known-entity set | Invisible enemies: A5 | S, A5 |
| GM invisibility | S | Not sent to a lower level (`entity_stream.cpp:34`) | Nothing | S, done |
| Own-side-only status | S | Poison and illusion stripped for the other side (136) | Other buffs: L11 | S |
| HP of others | S | No entity body carries HP (D: `packet_entity.h:101-116`; `hp` fields are own replies and notify) | Nothing | S, done |
