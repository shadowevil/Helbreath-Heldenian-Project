# Ticket order, questions, unverified

*Assessed 2026-11-30, HEAD b2ad1acd. Proposals only; no ticket was filed or changed. HH-0390 has protocol 6 in the working tree.*

## Contents

- No bump
- One bump
- Dependencies
- Questions for the user
- Unverified

## No bump

| # | Ticket | Side | Notes |
|---|---|---|---|
| A1 | Bounded text in send_notify_msg; password and account leaks (security S1-S3, S5) | server | first; security-sensitive review |
| A2 | RequestConfigData only after login (S4) | server | independent |
| A3 | Null and double delete in config senders (R1) | server | independent |
| B1 | Hash the bytes that are sent; one serializer per cache; no duplicate request; page finalize per download; ready check on all eight from every handler (L1-L7, L11) | both, deployed together or apart | do as **one** ticket: L1 without L5 exposes a hang, L1 without L3 stays cold. Saves 109 KB per enter at once |
| B2 | Reload loads before it replaces, both sides (L8) | both | |
| C1 | Palette type with presence, one tint helper, all sites, unsigned item_color | client | the colour ruling; independent of everything |
| C2 | Hair dye range and stored values (R2) | server | question 2 |
| C3 | Client reads the durability and value2 it is sent (R3, R5); gender from the cache | client | |
| C4 | No display_id 0 for unknown items; list placeholder | client | question 1 |

B1 is worth doing even though D replaces it, unless D starts at once.

## One bump

| # | Ticket | Needs |
|---|---|---|
| D1 | Login connection stays open until drained, with limits | (no bump by itself; server only) |
| D2 | Cache frame, manifest, digest-keyed files; login send (palette, items first), enter-world check, reload push; old messages deleted | D1; decide with HH-0434 |
| D3 | `limits` cache (HH-0434) | D2 |
| E1 | Item entry trimmed, texts length-prefixed in all caches (ends the 20-character NPC name cut, R6); glare, hero and special flags as item fields | D2 |
| E2 | Attribute texts filled and used, formatter tables deleted | D2 |
| E3 | Recipe cache; BuildItem by id; bitemcfg.txt and its generator deleted | D2 |
| E4 | Quest cache; QuestContents and NpcTalk by id | D2 |
| E5 | Map ids and map cache; map keys off the wire; teleport cache | D2, question 3 |
| F1 | Appearance without display ids, skirt, hide-armour, sub_type; status reserved byte; resolve pass on reload | D2 (select needs items) |
| F2 | NPC bodies without name[5]; client keyed by object id | none |
| F3 | Independent packet trims: GizonItemChange, EventGroundItem, MagicStudy*, EventFishMode, GiveItemFin*, GiveRefused (NPC by id: ends the Howard, William, Kennedy, Tom name match), value2 in PacketMapDataItem (R4), Killed and the player-name fields, positions in the item list, padding, dead packets | none |

F2 and F3 depend on nothing and can join HH-0390's version 6 now, if it is still unreleased. D2, E and F1 form one later group for one further bump; landing them together makes it one bump in total. HH-0433's wire changes should be added to whichever group lands first.

## Dependencies

A1, A2, A3 -> (any time). B1 -> D2 -> D3, E1-E5, F1. C1 before F1. D1 before D2.

## Questions for the user

1. Item base missing: recommended is to leave that one layer off a character, and to show a list slot as "Item <id>" with the null picture.
2. Hair dye: recommended is to step within 32-47, and to convert stored hair colours 0-15 to 32-47.
3. Stable map ids: a new column in the maps table (recommended), or an id assigned at boot and valid only inside one manifest.
4. Protocol: put F2 and F3 into version 6 with HH-0390, or keep everything for one version after it (recommended if 6 ships soon).
5. Cold first login: recommended is the select screen waits for palette, items, limits and balance (about 34 KB), with a progress line; the rest loads behind it.
6. Tester search names: ride the bump or stay (d-073).

## Unverified

- Nothing was run: no build, server, client or capture. S1-S4 are code-read; the password leak was not captured on a connection.
- The running server of the log excerpt may be a build older than HEAD; the hash recipes it used match HEAD's code for the seven caches that could be recomputed. The item mismatch could not be recomputed, because the client file holds one page.
- The overlay hang (L5) and the login truncation were not reproduced; the kernel send buffer size was not measured.
- Times are size over bandwidth. Packets per second in play were not measured: "per object in view" is from the send paths.
- Sizes of new caches and of the item entry are estimates from field widths and rows.
- "No reader" verdicts come from bare-name searches of both sides plus reading the handlers; templates and macros could hide one. Before deleting a field, remove it and compile.
- Whether the client shows ground-item durability; whether NearTypeB events are live; whether `itemColor` of the item cache is used beyond shop copies; which contents/*.txt repeat server tables.
- Whether sprite display_id 0 is mapped (what the wrong picture is).
- 2.20's own hair dye range was not looked up for question 2.
