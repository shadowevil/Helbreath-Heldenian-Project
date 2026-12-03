# Authority audit: low

*Sidecar of `../hh-0432-authority.md`; lines are of HEAD `b2ad1acd`.*

## 5. Low findings

- **L1 - Hold blocks steps, not swings or casts. V.** `action_pipeline.cpp:441,514`; the client no longer gates the swing either (`C/action/action_handlers.cpp:316`), only step and dash (247, 367). A dash's swing lands only after its step is accepted, so a held dash does nothing. Ticket: *Ruling: may a held player attack?*
- **L2 - Equipment kept for up to 10 s after the requirement is lost. V.** `release_item_handler` (1408-1486) and `state_change_handler` do not revalidate; `game.cpp:1357` does every 10 s. Equip with an angelic pendant, swap pendants, swing. Ticket: *Server: revalidate equipment when a stat changes.*
- **L3 - Give and exchange reach the whole view, not 1-2 tiles. V.** `packet_guard.cpp:117`. Ticket: *Server: give and trade at talking distance.*
- **L4 - Shop NPC anywhere on the map; sell and repair confirm test the map only. V.** `item_manager.cpp:993,2482,2863` pass on_screen false; `player_modes.cpp:116`. The sell price is computed in two places (short at 2689, int at 2524) and may drift. Ticket: *Server: NPC in view for buying, one sell price.*
- **L5 - City services work anywhere. V.** Hero mantle (`item_manager.cpp:3578`), angel pendant (6418), reward gold (`loot_manager.cpp` about 338), occupy flag (`war_manager.cpp:1892`), item upgrade (5391), free Magic skill 20 (`magic_manager.cpp:2866`), civil rights (`player_progression.cpp:290`, no dead test). Costs and limits are checked. Ticket: *Server: NPC test for city services.*
- **L6 - Quest and reward reroll. V.** Repeat TalkToNpc before accepting (`quest_manager.cpp:272-326`). Ticket: *Server: one quest offer per N minutes.*
- **L7 - A failed skill use has no cooldown; Pretend Corpse works in combat. V.** `skill_manager.cpp:394`. Ticket: *Server: cooldown on failed skill use.*
- **L8 - Party invite by name to anyone, any distance, unpaced. V.** `party_manager.cpp:284`. Ids and holes: HH-0427, HH-0429. Ticket: *Server: pace party invites* (with A20).
- **L9 - Restart has no server delay. V.** `player_session.cpp:56`; the 5 s count is the client's (`C/dialog_box_status_overlay.cpp:130`). Ticket: *Server: 5 s before a respawn.*
- **L10 - The first login of an admin character fixes its IP. V.** `login_server.cpp:1402`: whoever knows the password first owns the admin address. Ticket: *Admin IP set by hand only.*
- **L11 - Enemy buffs, attack delay and equipment ids are sent to all viewers. V.** `packet_entity.h:101`, `entity_stream.cpp:125-147`. Berserk, shields and slates are drawn, attack_delay drives the animation; leave, but defence, protection and slate flags that are not drawn could be stripped. Ticket: *Strip undrawn status flags per viewer.*
- **L12 - Ground items are sent with every attribute. V.** `entity_stream.cpp:703`; a client can read the stats of any item on the floor (d-099/HH-0435 overlap: the id is enough until picked up). Ticket: with HH-0435.
- **L13 - Shop contents by NPC config id from anywhere. V.** `shop_handler.cpp:17`; information only. Ticket: with L4.
- **L14 - Magic motion shows any spell id to viewers. V.** `action_handlers.cpp` `magic_payload`; fakes a cast, no effect. Ticket: *Server: show only a known, learned spell.*
- **L15 - Weapon or shield swapped around a cast. V; 2.20 same.** Hands are tested at release only (`magic_manager.cpp:512-518`). Ticket: *Ruling: hands at precast too?*
- **L16 - Any trade clears the connection clock check. V.** `clear_exchange_status` zeroes it (`item_manager.cpp:5113`). The check (`connection_monitor.cpp:329-353`) only disconnects and trusts the client's clock; speed is the budget's job. Ticket: *Remove the dead speed check.*
- **L17 - Dye target may be an offered item. V.** `item_manager.cpp:3507`. Ticket: *Server: no dye on an offered item.*
- **L18 - The fight-zone and sector counters take any attack attempt. V.** `action_handlers.cpp:374-383` counts activity per packet; affects spawn weighting only. Ticket: *Count activity on accepted actions.*
- **L19 - Entity damage numbers of every fight in view are sent. V.** `entity_stream.cpp:72`. Drawn as floating text, so needed; a client can sum a target's lost HP. Accept.

## 6. Already server-checked (do not re-audit)

- Motion: position, tile, server-clock budget, SP, a knockback step needs a pending knockback (declining one is A6); an unknown action row is refused.
- Attack: type against weapon, mastery and critical count (`combat_manager.cpp:1712`); reach, a targeted NPC's included; a dash needs mastery 100.
- Casting: precast tied to release, 1000 ms gate, INT, mastery, mana, no-attack zones, hands, range clamp, auto-aim within range.
- Damage: side, party, safe tile, crusade civilian and fight-zone rules at the hit.
- Items: every slot index, `set_item_pos` bounds, potion pace, pick up from the own tile, unique owner, weight and bag space.
- Shop: stock list, season, quantity 1..MaxItems, gold. Repair-all re-quoted at confirm.
- Trade: offers locked and re-verified, bounds, dead and combat tests.
- Bank: warehouse only; wizard tower study, gold and INT.
- Alchemy, crafting, slates: recipe, ownership and consumption. Hero mantle: whitelist before index, cost after add.
- Stats: level-up and majestic arithmetic; special ability cooldown; hunt mode at the city hall only.
- Teleport: RequestTeleport needs the server's approval token; recall locked 10 s after damage; city hall id removed.
- War: units spawn at the server's position; duty only in a crusade and 1..3 (HH-0276); map status of non-commanders holds only type 42 (mana stone).
- Party: both sides must agree. Chat: name, channel, mute and level are the server's. Talk: NPC by id, in view.
- GM: account, character, IP, level and GM mode for each command (`server_command.cpp:143`, `game_chat_command.h:16`).
- Login: version gate, name and password rules, six stats, class, ownership on enter and delete, one-time game entry, pre-init message gate (HH-0281), init data replay disconnects.
- A forged resurrection answer with no offer disconnects and jails (`player_session.cpp:142`).
