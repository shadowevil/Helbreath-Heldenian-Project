# HH-0432: combined plan of the three audits

*Assessed 2026-11-30 (pm). Everything is by reading; no exploit, build or capture was run. Sources: `hh-0432-authority.md` (HH-0433), `hh-0432-caps-cache.md` (HH-0434), `hh-0432-base-data.md` (HH-0435). Rulings: d-055, d-096 to d-099. Waits for the user's answers; nothing in it is implemented.*

## Contents

- Waves: what is done, in order.
- Questions: what the user decides, each with a recommendation.
- Not proposed: what stays as it is.

## Waves

| Wave | Content | Protocol |
|---|---|---|
| 0 Security | HH-0439 trade password leak and unbounded notify text; HH-0440 caches without login; base-data A3 sender crashes | none |
| 1 Server faults nobody should want kept | A3 manufacture, A9 poison without a hit, A11 majestic heal, A12 quest offers, A13 aimed items, A14 fishing and mining reach, A19 resurrection offer, A21 look bytes, A22 delete while online; S2 stat cap, S6 level-up gain 0, config ranges; small ones L2, L4, L16, L17, L18 | none |
| 2 Cache repair | base-data B1 (hash what is sent, no double download, hang), B2 reload, C1 uncoloured fallback at all 24 sites, C3 | none |
| 3 Client faults from wrong copies | catapult 5000/1500, equip weight, play-mode level, shop selector | none |
| 4 Behaviour the user accepts | the answers to questions 2 to 5 | some |
| 5 Cache rework | login connection stays open until drained; one manifest; palette and items first, then limits and balance; enter-world check; live push; old messages deleted | one bump |
| 6 Data moved to it | `limits` cache and its values, cost tables, formulas, recipes, quests, maps, texts; appearance, NPC body and packet trims | same bump |

Waves 0 to 3 do not depend on 5. Wave 2's hash repair is worth doing although 5 replaces it: it saves 109 KB on every world entry at once.

## Questions

**1. Protocol.** HH-0390 takes 5 to 6. Recommended: everything here that changes the wire lands together in one later bump (7).

**2. Faults 2.20 has too** (fixing them changes original behaviour). Recommended: fix all.
- A1 bows hit any tile of the map: clamp to the spell range.
- A2 the client picks its swing direction: the server derives it from the positions (needs A7 in the same change).
- A4 logging out of a fight is instant: the character stays in the world 10 s after its last damage.
- A5 spell-invisible players are sent to every client (d-067 open question): not sent to viewers who may not see them.
- A8 a silent client becomes immune after 7 s: remove the rule.

**3. Player control under lag.** A6 knockback and A7 confusion are applied by the victim's client. Recommended: the server applies both (client and server, in the wave 5 bump); play may feel different with high latency.

**4. New limits on honest play.** Recommended: yes to each.
- A15 crafting needs its tool (what 2.20 requires is looked up first).
- A16 a trade needs the partner's consent and nearness.
- A18 and L5 charged teleport and city services need their NPC near.
- A20 chat and requests are paced per player.
- A23 too many connections from one address refuses instead of banning for good.
- A10 the early spell release window is made smaller after measuring real latency.
- L9 restart waits its 5 s on the server.
- L3, L6, L7, L8: shorter reach for giving, and pacing for quest offers, failed skills and invites.

**5. Rulings.**
- L1, may a held player attack? Recommended: yes, as 2.20 does not test it (2.20 unverified; looked up first).
- L15, are the hands tested when a cast starts too? Recommended: no, leave 2.20's rule.
- A17, only the commander summons war units: with the guild rebuild (d-085). Recommended: wait.

**6. Caps.**
- Summon points 12000 (constant) or 30000 (config). Recommended: one config value; the 2.20 and 3.82 values are looked up and proposed first.
- Storm blade reach 3 (client) or 4 (server). Recommended: the original's value, looked up first.
- Costs such as the hero mantle and war units: Recommended: server constants sent by cache, not operator config.
- Action timings stay compiled: prediction proves itself against them. Recommended: yes.
- The `limits` file is sent whole at login (1 to 2 KB, derived). Recommended: yes.

**7. Base data.**
- An item whose base is missing: Recommended: that layer is not drawn on the character, and a list slot shows "Item <id>" with a blank picture.
- Hair dye: the server steps 0 to 15 as 2.20 does (2.20 Game.cpp:30901, measured), but creation stores 32 to 47, so one potion gives black hair. Recommended: step within 32 to 47 and convert stored 0 to 15.
- Maps get a stable id. Recommended: a new column in the maps table; that moves `sql_release`, so it is asked.
- The select screen waits for palette, items, limits and balance (about 34 KB cold) with a progress line, and the rest loads behind it. Recommended: yes.

**8. Tester builds.** The TEST and PROD generator refuses while `TESTER_ONLY` is defined, so the tester menu (no permission test, d-073) cannot ship by accident. Recommended: yes.

## Not proposed

- L10 (admin address fixed by the first login), L11, L14, L19 and A5's drawn buffs: accepted as they are, or cosmetic.
- What stays in the client: input, pathing, step prediction, animation, effects, camera, light and weather drawing, dialog layout, bag positions, instant pre-checks, tooltips, sound, local settings, chat filters, and the hash-checked cache files.
- Guild values wait for the guild rebuild (d-071).
