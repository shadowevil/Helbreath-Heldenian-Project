# Authority audit: critical and high

*Sidecar of `../hh-0432-authority.md`; lines are of HEAD `b2ad1acd`.*

## 3. Critical and high findings

**A1 - critical - Bow shots have no range. V**
`S/combat_manager.cpp:1803` returns true for types 2 and 25; nothing after it (`attack_hit_chance` 2685) tests distance or line of sight.
Exploit: CommandMotion/Attack, type 2, own x,y, any dX,dY of the map, bow and arrows equipped. Each swing rolls against the player, NPC or war structure there; a Firebow also lays fire on that tile. The attacker can stand where nobody sees it.
2.20 same: only types other than 2 and below 20 are limited to one tile (Game.cpp:11375). No ticket covers it: HH-0270 fixed C1, C2 and H1 and left M1 to a separate one that was not filed.
Change: clamp to the view rectangle the spells use (`MaxCastRangeX/Y`), server-only. Both the aimed tile and the Directional bow walk (`action_handlers.cpp:457`).
Ticket: *Server: limit bow shots to the cast range.*

**A2 - high - The attacker's direction is the client's word and halves defence. V; 2.20 same**
`action_handlers.cpp:410` stores the packet's `dir`; it is recomputed only for a targeted NPC (393). `combat_manager.cpp:2787`: attacker dir equal to the target's dir halves the target's defence ratio (2.20 Game.cpp:13011).
Exploit: set `dir` to the victim's facing, which every viewer receives. Every hit counts as a back attack and the raw hit ratio doubles against players (within the ratio caps).
Change: compute the direction from the two positions for every aimed swing. Confusion turns the swing in the client (`C/action/action_handlers.cpp:322`), so do it together with A7.
Ticket: *Server: derive the swing direction from positions.*

**A3 - high - Manufacture charges the wrong materials. V; 2.20 same (Game.cpp:43761-43774)**
`S/item_manager.cpp:4205-4231` matches the six offered slots in any order, but 4318-4328 charges offered slot x with recipe position x's count.
Exploit: for a recipe with k used positions, 6-k offered slots are charged 0. PacketRequestBuildItem with `item_ids = [junk, junk, junk, ore, ore, ore]` for SuperCoal (k=3) charges the junk and keeps all three ores. With k=4 two of four materials are kept, with k=5 one of five. The one junk slot may be named again: it is erased on the first charge and the later ones only log.
Measured in `sources/database/gamedata/builditem_configs.data.sql`: all counts are 1; 51 of 97 recipes have k<=5 (1 with two, 2 with three, 31 with four, 17 with five); the 46 with six are safe. Offered and equipped slots are not excluded either. An honest client with a stray item in a slot can lose the wrong material.
Change: charge the slots the match recorded, refuse a slot that matched nothing, refuse offered and equipped items.
High, not critical: at k=2 and 3 (3 recipes, intermediates) it is free value, but a skill roll and two requests per 3 s tick limit it, and the six-material goods are safe.
Ticket: *Server: manufacture consumes the matched materials.*

**A4 - high - Logging out of a fight is instant. V**
The 10-second countdown is only in the client (`C/dialog_box_sys_menu.cpp:249-256`, `C/screen_on_game.cpp:512-521`). On a closed socket `S/game.cpp:844-990` removes the character at once and saves it with its HP and place. (A Debug build cuts the countdown to 1 on window close, `C/game.cpp:331`; a Release build does not.) Path: the socket error queue calls `delete_client` (`S/wmain.cpp:94-100`).
Exploit: close the socket at 10% HP; the character is gone from the map in one tick, no kill, no drop.
Change: keep the body in the world for N seconds after damage (the 10 s recall lock already has the timestamp, `item_manager.cpp:2050`), save at the end, and let a re-login take it over. Touches duplicate login (`login_server.cpp:1360-1390`) and the socket lifetime, so it needs design. The duration is the user's call; 2.20 also removes at once (Game.cpp:502-509).
Ticket: *Server: a character in combat stays in the world after a disconnect.*

**A5 - high - Invisible enemies are sent to every client in view. V**
`S/entity_stream.cpp:34-37` withholds only admin-invisible players. A spell-invisible enemy is sent in full, name, position and every step (218-223, 111-121), with a flag; the client is what does not draw it (`C/render_helpers.cpp:289-314`, `C/player_controller.cpp:278,472`).
Exploit: ignore the flag; invisibility does not exist. The same bytes are in the packet capture, so no client change is even needed.
**Already ruled in principle:** d-067 (`decisions/world-screen-and-mcp.md`) says "Invisibility is an interest test, not a wire flag". HH-0248 built that for admin invisibility only and left the spell as its open question Q1 (2.20 sends the flag, d-055); no later answer was found in the decisions. Ask Q1, do not reopen d-067.
Change: make spell invisibility an interest test (`reconcile` is already kept for it, `entity_stream.cpp:472`): leave on going invisible, appear on reveal, own side and detect-invisibility excepted. Collisions with an unseen player must reject the step without naming it. Server-only if the client accepts a blocked step with no entity (U).
Ticket: *Server: do not send spell-invisible players to viewers who may not see them (HH-0248 Q1).*
