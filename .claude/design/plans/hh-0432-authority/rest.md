# Authority audit: rest

*Sidecar of `../hh-0432-authority.md`; lines are of HEAD `b2ad1acd`.*

## 7. The older audit, item by item

Old ids are written HH-0267:X (client-authority.md) and HH-0268:n (client-to-server.md); A and L ids without a prefix are this document's.

| State | HH-0267 items |
|---|---|
| Fixed | C1, C2, C3, H1-H6, H8, H9, M2, M3, M4, M6 (view range, see L3), M10 (duty: HH-0276, rest HH-0312), L3 (view range, see L3), L4, L9 (`uint32_t temp_price`, `item_manager.cpp:944`), L11 |
| By design | L1 (the client picks when to pull the fish; the outcome is rolled by the server) |
| Open | M1 -> A1; H10 -> A4; M5 -> A20; M7 and M9 -> A14; M8 -> A13; L2 -> L8; L5, L6, L7, L10 (the place parts) -> L5; L8 -> L7 |
| Settled, still in the code | C4: the tester menu, section 9 (d-073) |
| Changed | H7 -> L1 (the client no longer gates swings); D1, D2 the server has its own table; D3 harmless now (token); D4 -> L4 |

| State | HH-0268 findings and corrections |
|---|---|
| Fixed | 2, 3, 4, 6, 7 (id removed), 8, 9 (`war_manager.cpp:983`), 10 (init data carries hashes only, `init_data.cpp:75`), 16 (no mode field); correction 3 (approval token), 7 |
| Partly | 5: crusade and 1..3 tested, guild master part HH-0312; 11: teleport list, charged teleport and Heldenian list have handlers; 13: split ids exist |
| Settled | 1, 14 (d-073) |
| Withdrawn there | 12 (correction 1) |
| Not re-verified | 15, 17-22 and corrections 2, 4-6, 8, 9: message shape and naming (HH-0288), no authority effect |

Server to client (HH-0269): invisible players and status -> A5, L11; the rest of that file is field clean-up, not authority.

## 8. Stay client, and why

| Keep in the client | Why |
|---|---|
| Keyboard, mouse, walk-to path, attack/approach choice (`C/action/intent_resolver.cpp`) | Only proposes; every result is re-tested |
| Step prediction and reconcile (`C/action/reconcile.cpp`) | Hides latency; the server can always reject |
| Action animation, interpolation, effects, floating text | Cosmetic, server sends the facts |
| Camera, zoom, minimap drawing, light and weather drawing | Cannot be enforced; the view window is the server's |
| Dialog layout, scroll, sort, hotkeys, bag positions | Convenience; positions are bounds-checked and stored |
| Pre-checks (mana, gold, weight, level, tool) | Instant feedback only; the server repeats them (A15 is the gap) |
| Spell area preview, cursor target, tooltips, names | Presentation of data already sent |
| Sound, music, fonts, resolution, settings.json | Local preference |
| Chat filters, whisper list, chat history | Local preference |
| Logout, restart and crafting countdown display | A display; the rule must be the server's (A4, L9) |
| Config cache (item, spell, NPC, map data) | Hash-checked each login; only display and prediction use it (d-099) |
| Login form checks, remembered account name | Convenience; repeated by the server |
| Ping and clock display | Never used for rules |

Look bytes and bag positions are the player's choice but must stay range-checked by the server (A21).

## 9. Settled or owned by another ticket

- **Tester menu (d-073):** no permission test (`client_common_handler.cpp:127-553, 827-844`) and `TESTER_ONLY` is defined for every build (`sources/dependencies/shared/build_flags.h`). Not a finding by ruling; **critical if a public build ships with the line in**. Proposed guard: the TEST/PROD generator refuses while it is defined (needs the user).
- HH-0312 commander duty (d-085, blocked). Guild stubs: HH-0263, HH-0430, HH-0381 (d-071).
- HH-0372 login and creation limits (d-098). HH-0399 refusal reasons. HH-0390 bank slots (d-097). HH-0402 server change (d-096).
- HH-0403 teleport to a missing map. HH-0416 tester use after delete. HH-0426 gates. HH-0427 and HH-0429 party. HH-0428 dynamic objects.
- HH-0434 hard-coded caps and HH-0435 static data in packets: their own audits.

## 10. Not covered and unverified

- Nothing was run: every exploit is by reading.
- Not covered: transport (key stream, framing, buffer sizes), server admin console, agent bridge, database tools, guild code (stubs), apocalypse internals, NPC AI, and the sell/repair price formulas.
- Unverified: 2.20's rules for A7, A15, A17, L1; which crafting tool each request needs; whether another client survives A21's bytes; how A5's blocked step looks to the client; whether the occupy flag item can be made at all (A13); real timing of A10.
- Derived: the effects of A22, A11's dead case, and that no packet carries another player's HP.
- The older audit's `server-to-client.md` was read in part (about the first third); its visibility parts were re-done from code instead.
- `S/item_manager.cpp`, `war_manager.cpp`, `party_manager.cpp`, `player_session.cpp` and `game.cpp` are being edited now; lines are HEAD's.
