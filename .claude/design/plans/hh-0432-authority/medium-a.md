# Authority audit: medium a

*Sidecar of `../hh-0432-authority.md`; lines are of HEAD `b2ad1acd`.*

## 4. Medium findings

**A6 - A knocked-back player decides whether to be moved. V**
The server records the knockback and sends DamageMove; the victim's client plays it and asks for the step (`action_handlers.cpp:37-57` `claim_knockback`, `action_state.cpp:152`; recorded at `notify_sender.cpp:168`). A client that never sends it stays on its tile, with no stun or range loss. NPCs are moved by the server (`action_pipeline.cpp:316`).
Exploit: drop the DamageMove reply: immune to knockback, keeps attacking in melee.
Change: the server moves the player (or applies the pending step when the claim has not come within a round trip) and broadcasts it, and the client only draws it. Client and server work, protocol bump; 2.20 is client-driven too (Game.cpp:1061, 13812), so a user call. HH-0153 and HH-0291 closed the opposite hole (unsent knockbacks claimed) and did not decide this one.
Ticket: *Knockback applied by the server.*

**A7 - Confusion is applied by the victim's client. V**
The server only keeps the flag (`S/magic_manager.cpp:2476`; in `S/action/` only the knockback claim reads it, `action_handlers.cpp:46`: no step or swing is turned); the client reverses the direction (`C/action/action_handlers.cpp:195,289,322,378`). Gain: ignore the flag, immunity to the spell.
Change: the server turns the requested direction and the client stops turning it, in the same build (protocol bump: the meaning of `dir` changes). Feel changes under latency: user call.
Ticket: *Confusion reversed by the server.*

**A8 - Going silent makes a player unhittable. V; 2.20 same (DEF_RAGPROTECTIONTIME, Game.cpp:13147, 31212, 31729)**
Physical (`combat_manager.cpp:2906`) and magic (463, 916) damage is dropped when the target's last message is older than `timing.lag_protection_ms` (7000, `server_config.cpp:123`); the client is dropped at 30000 (115).
Exploit: send nothing, not even CommandCheckConnection, for 7 s, then stand immune for up to 23 s, send one packet and repeat. Not usable to fight, but holds a tile, a doorway or a flag, and covers a fight's last seconds.
Change: drop the rule, or limit it to a once-per-fight grace. User call, 2.20 rule.
Ticket: *Lag protection: limit or remove.*

**A9 - A poison-prefix weapon poisons without a hit or a PvP test. V; not in 2.20's attack handler (Game.cpp:11372-11401)**
`action_handlers.cpp:437-451`: before any hit roll, for any player on the aimed tile; only the attacker's own place is tested (417). No side, party, safe-tile, peace, GM or invincible test, and no PK consequence.
Exploit: an ordinary Attack at a townsman or party member, outside the attacker's own town; the target is poisoned even in safe-attack mode. Needs no forged byte.
Change: apply it after a landed hit, behind the same target rules as damage.
Ticket: *Server: prefix poison needs a landed, allowed hit.*

**A10 - A cast can be released about 340 ms after its start. D (timing)**
The burst allowance (1000 ms) prices the 1408 ms precast at 95% (`S/action/action_state.cpp` `within_budget`, `take_precast`), so from idle the release may follow in about 340 ms. The next cast pays it back, so the rate does not rise; the interrupt window shrinks by a second. The allowance exists for lag.
Change: a smaller burst for Magic releases only, measured against real latency.
Ticket: *Smaller burst allowance for spell release.*

**A11 - Majestic stat change is a full heal. V**
StateChangePoint (top-level id, so no dead test): `S/player_progression.cpp:98-177` restores full HP, MP and SP (169-172) anywhere, in combat, for 1 majestic point. A dead player sending it gets HP while `m_is_killed` stays set (D: odd half-alive state).
Change: refuse when dead or within the 10 s damage lock, and clamp rather than restore.
Ticket: *Server: majestic stat change neither heals nor runs while dead.*

**A12 - QuestAccepted can be sent at any later time. V; 2.20 same (Game.cpp:41978-42004)**
`m_asked_quest` is set by the talk (`quest_manager.cpp:109`) and never cleared; `quest_accepted_handler` (328-360) tests nothing else.
(a) Crusade quests 41 and 42 (assign_type 1, type 10, measured in `quest_configs.data.sql`) teleport to huntzone1/2 (336-343): talk once to the city hall officer in a crusade, then one 6-byte QuestAccepted per escape, from any map, in combat, after the crusade too, until relog.
(b) After turning a quest in, accept it again without the officer: the reward is 0 but the contribution is paid again, past `contribution_limit` (20..1000 in the data, up to 15 per quest), still needing the kills each time.
Change: clear `m_asked_quest` on accept, refuse, cancel, map change and completion; require the NPC in view; re-run the search limits.
*Amended 2026-11-30 (PM, d-100: no limit may reach honest play):* no officer-in-view test. The accept holds at any distance on the map where the offer was made (the offer remembers its map, so a changed map clears it by that test), once, with the active-quest refusal, the search limits and the talk's own two tests (town matches the map, no player kills). A refused pending offer answers with a NoticeMsg line.
Ticket: *Server: an offered quest is accepted once, at the NPC.*

**A13 - Aimed items have no distance test. V**
`deplete_dest_type_item_use_effect` (`item_manager.cpp:3475-3505`) passes the client's dX,dY to `set_construction_kit` (`war_manager.cpp:533`), `set_occupy_flag` (2001) and `plant_seed_bag` (6190).
Exploit: plant a war structure, a flag or a crop on any tile of the map; a Constructor builds beside the enemy strike point without going there. `set_occupy_flag` also never tests that the map is the battlefield (2009-2023). Not under the 100 ms pace.
Related, U: `get_occupy_flag_handler` creates the flag by a Korean name (1904) and may find no item.
Change: the tile is one the client can draw (14 columns, 11 rows), for seeds, kits and flags, as HH-0450: no original and no honest client limits it further, so the 2 and 1 tiles first proposed here are dropped. Map test for flags, the d-076 pace.
Ticket: *Server: distance, map and pace tests for kit, flag and seed.*

**A14 - Fishing and mining work at any distance. V; 2.20 same for mining (Game.cpp:11402)**
Fishing: `item_manager.cpp:2317-2349` stores the aimed tile; `fishing_manager.cpp:178-195` measures the fish from that tile, never from the player. Mining: `action_handlers.cpp:515` calls `check_mining_action` (`mining_manager.cpp:120`) with the aimed tile even when reach zeroed the swing.
Exploit: one safe spot, every fish and mineral of the map.
Change: fishing reaches the tiles the client can draw (14 columns, 11 rows), as the honest client has no shorter limit; mining reaches what a critical hit with an axe does (2 tiles). Ticket: *Server: reach tests for fishing and mining.*
