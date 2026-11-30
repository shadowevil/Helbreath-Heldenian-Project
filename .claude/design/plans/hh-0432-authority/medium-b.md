# Authority audit: medium b

*Sidecar of `../hh-0432-authority.md`; lines are of HEAD `b2ad1acd`.*

## 4. Medium findings, continued

**A15 - No tool or place for alchemy, crafting, slates and manufacture. V (server), U (what each tool is in 2.20)**
`crafting_manager.cpp:51,234`, `item_manager.cpp:4139,4924` never look for the bowl, vessel or hammer; only the tool's dialog in the client does.
Exploit: send the request directly: no tool, no durability wear, anywhere.
Change: require the tool in the bag (hammer equipped, anvil if 2.20 has it), checked against 2.20 first.
Ticket: *Server: require the crafting tool.*

**A16 - A trade window is forced open and not re-checked for distance. V**
`item_manager.cpp:3771-3790` sets both players to exchange mode on one packet; the partner's consent is not asked, only its combat mode and place are tested. Set and confirm do not re-test distance.
Exploit: force the window on a player at will; the partner is moved into a locked state until it cancels. No item is lost.
Change: a request/accept step (client work, user call) and a distance test on confirm.
Ticket: *Trade: consent and distance.*

**A17 - Any duty can summon war units. V**
`war_manager.cpp:1026-1156` tests crusade, joined id, points, type and place, but not `m_crusade_duty == 3`. Points come from kills (`loot_manager.cpp:163`, `entity_manager.cpp:531`); `check_commander_construction_point` (496) hands them to the commander every 3 s for duties 1 and 2 only.
Exploit: a player with no duty keeps every point and summons Light War Beetles, golems or catapults by SummonWarUnit; duties 1 and 2 have the 3 s before the sweep.
Change: require duty 3 (the honest menu is the commander's). Interacts with HH-0312 and d-085: until guilds return, nobody honest is commander, so ask with the guild rebuild.
Ticket: *Server: only the commander summons war units.*

**A18 - Teleport services need no NPC and have no damage lock. V**
`teleport_list_manager.cpp:256` (charged teleport) and the list test only the map's location name; the Heldenian list (`war_manager.cpp:1474`) is header-only with no place test, and answers coordinates only.
Exploit: pay and leave from any tile of the town map, mid-fight. Change: teleporter NPC in view and the 10 s damage lock.
Ticket: *Server: charged teleport needs the NPC and no recent damage.*

**A19 - A resurrection offer never expires. V**
`m_is_being_resurrected` is set at `magic_manager.cpp:2720` and cleared only by an answer (`player_session.cpp:138,163`); `request_restart_handler` (56-126) leaves it, and the answer tests neither dead nor time.
Exploit: be offered a resurrection, press Restart instead, keep the offer; send RequestResurrectAnswer=1 later: alive, it gives half HP, full MP and SP and hunger 100; dead again elsewhere, a free self-resurrection on the spot. One use per offer.
Change: clear on restart, map change and logout; require `m_is_killed`; 60 s limit. 2.20 has no such offer (grep); 3.82 has it with the same flag (g382.cpp:52219-52245), so the fix is judged against 3.82 (d-055).
Ticket: *Server: a resurrection offer ends with the death it was made for.*

**A20 - Chat is not paced, and other requests are not either. V**
`chat_handler.cpp:35` has no interval; shout and faction channels cost SP only, nothing under firm stamina. Combat toggle, stop/turn, equip/release, party, shop contents, repair and sell quotes have no rate either, and several broadcast or log per request.
Exploit: thousands of broadcasts a second to a whole map, log growth. The 3 s `m_skill_msg_recv_count` disconnect covers build, brew and craft only.
Change: one per-player token bucket at dispatch by class (chat, broadcast, query), logs capped with `refusal_log_limiter`.
Ticket: *Server: rate limit per request class.*

**A21 - Character creation accepts any look bytes. V (server), U (effect)**
`login_server.cpp:373-377,501-536` stores gender, skin, hair style, hair colour and underwear unchecked; `player_persistence.cpp:392-412` then makes owner type 0 (or a skin offset alone) from gender 0 and sends the rest to every viewer.
Exploit: a character whose type is not a player type or whose sprite indices are out of range, shown to everyone near it. Whether the other clients draw wrong, skip it or fail was not traced. Gender-limited equipment is also passed by neither gender.
Change: refuse gender outside 1..2, skin 1..3, style, colour and underwear outside the shared table, with `invalid_*` reasons (HH-0399 adds reasons). Clamp on load for existing rows.
Ticket: *Server: validate the look of a new character.*

**A22 - A character can be deleted while it is in the game. V (code), D (effects)**
`login_server.cpp:681-740` never looks at `m_client_list`. The online character's next save is an upsert keyed on the name that also sets `account_name` (`db/player_store.cpp:1124-1143`).
Exploit: online as X, delete X on a second login connection. X comes back at the next save. If another account takes the name X in between, that save overwrites the new character and moves it to the first account: the other player's character is gone.
Change: refuse or close the session first on delete; make the save an UPDATE limited to the account (no insert, no `account_name` in SET).
Ticket: *Server: no delete while online, and a save never changes a character's account.*

**A23 - One address loses service after ten connections, for good. V**
`login_server.cpp:1179-1200`: the tenth game connection from one address writes a permanent ban (`banned_list`). Not an authority hole: players behind one address can be banned by one of them, who only opens sockets (no login needed).
Change: refuse the connection, no stored ban; overlap with d-098/HH-0372, not covered by it as ruled.
Ticket: *Server: too many connections from one address refuses, does not ban.*
