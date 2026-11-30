# Migration tickets

*Assessed 2026-11-30 (HH-0434). Proposed, not filed.*

## Contents

- Order
- Questions for the user
- Unverified

## Order

Each is a separate change; a value's old path is deleted in the ticket that moves it (d-049).

| # | Ticket | Rows | Needs |
|---|---|---|---|
| 1a | Server: refuse levelup_stat_gain 0; one number in the majestic test and price | S6 | - |
| 1b | Server: enforce max_stat_value on level-up and majestic | S2 | - |
| 1c | Server: party limit 9 | S30 | HH-0429 |
| 1d | Server: config ranges from real widths | S2-S5 | - |
| 1e | Wire: war points to int32 (bump) | S9 | Q1 |
| 1f | Server: one summon cap | S13 | Q2 |
| 2 | Client faults: Catapult 1500, play-mode level 100, equip weight, storm reach, shop selector above what Buy accepts | S11, S35, S28, S26, S21 | Q3 for reach |
| 3 | List-form cache messages, all eight caches moved (bump) | - | Q1, HH-0435 |
| 4 | Shared registry, `game_limits`, writer and reader | - | - |
| 5 | Server provider: build, validate, hash, login send, enter-world check | - | 3, 4 |
| 6 | Client store: receive, validate, swap, disk file, refuse without it | - | 5 |
| 7 | Move the six caps; delete PacketServerConfigUpdate, the repeated fields and the client defaults | S1-S5, S7, S8 | 6, HH-0390 |
| 8 | Live push and on_limits_changed; creation, level-up, majestic | S2-S7 | 7 |
| 9 | Cost tables: hero, units, flag, angel, cape, necklace, angelic | S10-S19 | 6 |
| 10 | Formulas in Balance: shop, upgrade, mana, cast chance; drop `discount` | S16, S20, S24, S25 | 6 |
| 11 | Timings and level gates; reach; balance numbers | S22, S26, S29, S32-S37 | 6 |
| 12 | Texts built from limits | S36, S37, S39 | 9-11 |
| 13 | Recipes cache | S31 | HH-0435 |
| 14 | Literals name their bound | S21, B6-B18 | - |
| 15 | Disk file hardening and the reload faults of the eight caches | - | 3 |

S27 and S38 go to HH-0435. S12 stays with d-072; S39 guild values wait for d-071. S23 needs no work.

## Questions for the user

- Q1. Do the new messages share the pending 5 to 6 bump (HH-0390 tree), or take 7?
- Q2. Summon points: 12000 (constant) or 30000 (config) as the cap? Also the 2.20 baseline (d-055) was not compared.
- Q3. Storm blade normal reach: 3 (client) or 4 (server)?
- Q4. Action timings stay compiled because prediction has static_asserts on them. Is that right, or should they become server data later?
- Q6. Limits at login: sent whole every time (recommended, 1-2 KB), or a hash exchange at login and sent on mismatch only?
- Q5. Do the costs (hero, units) become operator config, or stay server constants sent by cache?

## Unverified

- Nothing was built or run. Every divergence is from reading, including the division by zero (S6).
- The 2.20 and 3.82 source values were not compared against the GitHub organization, so no row says which side is right.
- Blob size 1-2 KB and mana rounding differences: derived.
- S36 delete level and beginner dungeon limits, server sell limit, appearance field checks: not found or not read.
- CHR above 210 through bonuses (S20).
- Guild numbers (d-071).
- c/agent_bridge.cpp and effect/animation files were not swept for literals; sweeps dropped lines matching drawing and layout patterns, so a number on such a line can be missed.
- The line of each server.json key and dirty file will shift when HH-0390 and HH-0424 land.
