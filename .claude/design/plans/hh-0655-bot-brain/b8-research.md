# HH-0670 (B8: party, trade, chat) research

*Researcher (Sonnet), 2026-12-06. V = read in code that day; U = unverified. Paths under `sources/` unless noted. Line numbers as of 2026-12-06.*

The bot host handles none of this yet (V): `bot_session::on_game_packet` (`bot_host/bot_session.cpp:862-883`) drops `CommandChatMsg`; `bot_character::on_notify` (`bot_host/bot_character.cpp:139-179`) has no party or exchange cases.

## 1. Party

- Client to server, `CommandCommon` sub-types (`dependencies/shared/net/net_messages.h:141-144`, V): `RequestAcceptJoinParty` 0x0A30, `RequestPartyInvite` 0x0A32, `RequestPartyLeave` 0x0A33, `RequestPartyMembers` 0x0A34. Structs (`packet/packet_request.h`): `PacketRequestPartyInvite` = header + `name[CharNameLen]` (246-250); `PacketRequestAnswer` = header + `uint8 accept` (255); leave/members header only. Build like `give_item` (`bot_session.cpp:344-358`).
- Server to client (`net_messages.h:249,263,270,271`): `QueryJoinParty` 0x0B81 = header + inviter name up to 10 bytes, maybe unterminated (use message length; `notify_sender.cpp:1710`, client `network_messages_party.cpp:135`); `Party` 0x0BA2 `{event,result}`; `PartyMember` 0x0BAB `{event,result,name}`; `PartyMembers` 0x0BAC count + names. Events (`net_messages.h:439-448`): create_result 1, disbanded 2, member_joined 4, member_left 6, already_in_party 7, cleared 8.
- **0x0A32 means "ask to join the named player's party"** (`server/party_manager.cpp:311-368`). The target gets `QueryJoinParty`; whoever answers yes leads (`party_manager.cpp:749-795`, create path 550-561). Bot "invites" a player = bot sends 0x0A32; the player leads. A player inviting a bot arrives as `QueryJoinParty`; the bot accepting leads.
- Refusals (event 7 to the requester, `party_manager.cpp:315-366`): requester in a party or already pending; target in combat mode (`appearance.is_walking`, `entity/appearance.h:35`) or forced_logout; other side; target Processing. No distance/map check (found by name server-wide). No cooldown, no timeout (U) - pacing is bot-side. Cap `MaxPartyMembers = 8` (`net_constants.h:28`, `party_manager.cpp:169`).
- Accept/decline: `client_common_handler.cpp:107-114` drops accept > 1; decline notifies event 7, clears both (`party_manager.cpp:721-747`). Leave 0x0A33 removes (op 4, `party_manager.cpp:696`), event 6 to all, party deleted at <= 1 member with event 2 (220, 666-684); the same message withdraws a pending request (294-308).
- Exp share (`server/player_progression.cpp:429-501`): Confirm party, `v2 = (exp + exp*(n/8))/n`, n = alive members on the same map; n/8 integer = 0 below 8, so plain split. Every member gets the share of any member's kill; no distance limit; untouchable members get nothing. A party is not an exp speed-up per head.

## 2. Exchange

- No request/accept step: the initiator's `ExchangeItemToChar` opens both windows.
- Client to server (`net_messages.h:133-136`): `ExchangeItemToChar` 0x0A1E `PacketRequestGiveItem {item_index, amount, target_object_id}`; `set_exchange_item` 0x0A1F `PacketRequestItemAmount`; `confirm_exchange_item` 0x0A20 `PacketRequestConfirmExchange {offer_revision u32}`; `cancel_exchange_item` 0x0A21 header only.
- Server to client (`net_messages.h:233-236`): `OpenExchangeWindow` 0x0B5E and `set_exchange_item` 0x0B5F (`PacketNotifyExchangeOffer`, `packet_notify.h:677-685`: side 0 mine/1 theirs, item_index, amount, owner_name, PacketItemInstance, offer_revision); `cancel_exchange_item` 0x0B60; `ExchangeItemComplete` 0x0B61. Every offer bumps the shared revision (`item_manager.cpp:5116`).
- Receive-only bot: parse open + later offers (track the revision), send 0x0A20 with the latest revision after a delay, parse complete (items arrive via `ItemObtained`, `bot_character.cpp:151-152`), parse cancel, send 0x0A21 to refuse. Confirm valid with equal non-zero revision and at least one side offering (`item_manager.cpp:3899-3907`); completes when both confirmed (3909-3910).
- Server checks (`item_manager.cpp:3748-3807`): amount within stack; initiator not trading or changing server; target by object id, player, alive, not hidden; same map within view (`packet_guard.cpp:23-28,117-148`, 12+3 tiles); target not trading, not combat mode, not on a fight-zone map (3773). Up to 4 offers per side (`client.h:265`); change after confirm cancels (3838-3843); weight refusal `refuse_trade_for_load` (5231); free-slot check (3930-3936). **No timeout (U)**: a silent bot locks both until cancel, hit, teleport or logout - the bot needs its own timeout. Gold is bag item id 90 (148); whether the client offers it is U.

## 3. Chat

- Send: `PacketRequestHeaderOnly` with `msg_id = CommandChatMsg` (0x03203204) + NUL-terminated text, at most 91 bytes with NUL (`server/chat_handler.cpp:44-56`). Same id carries slash commands (d-079).
- Prefixes (`chat_handler.cpp:78-152`): none or `^` local; `!` shout (level > 10, SP >= 5, costs 5); `~` faction (level > 1, SP >= 3); `$` party (SP >= 3); `@` sends nothing. **A failed gate silently becomes local**, so pre-check before a shout. SP charged only when `m_time_left_firm_stamina == 0`. Reach: local in view, shout all maps, faction same side, party same id; crusade skips opposing sides for shout/local. Blocked accounts skipped (28). No cooldowns (V). No 2.20-style mute found (U).
- Whisper is a mode: `/to <name>` (`server/game_cmd_whisper.cpp:11-64`) -> `WhisperModeOn` 0x0B35; lines then go to sender + target (send_mode 20, `chat_handler.cpp:172-176,273-283`); `#` = one local line in whisper mode; `/to` alone clears. Bot reply = `/to Name`, line, `/to`.
- Relay (`packet/packet_chat.h`, protocol 21): `PacketChatRelayHeader` 19 bytes = header(6) + name[CharNameLen] + chat_type (0 local, 2 shout, 3 faction, 4 party, 10 GM, 20 whisper) + flags (gm_tag 0x01). `header.msg_type` = sender object id. Own lines echo back.

## 4. Bot host today

- `send_game` private (`bot_session.h:256`); typed senders like `give_item` (`bot_session.cpp:344`); no chat/party/exchange senders.
- `on_game_packet` (`bot_session.cpp:862`) calls `m_parser.apply` then switches; add a `CommandChatMsg` case. `on_notify` (`bot_session.cpp:926`) handles only teleport, hp, killed.
- `bot_world_view` (`bot_world_view.h:21-40`) keeps no player names; names are in `EntityPlayerBody.name` (`packet_entity.h:101-107`) and the chat relay.
- Hooks: per-tick in `bot_population::run_agent` (`bot_population.cpp:234-326`) beside `update_survival`; `bot_brain::next_task` (`bot_brain.h:81`). Hunt turns combat mode off at visit end (`bot_tasks_hunt.cpp:1243`).
- Traits `chattiness`, `sociability` exist (`bot_config.h:117`, `bot_knowledge.cpp:142-143`); behaviour `party_hunter` (`bot_config.cpp:31`). No party/trade/chat config yet. `bot-names.json` is generated when missing (`bot_names.h:25-27`), so bot-chat.json follows that.

## 5. Real-player check

- Bot asks to join: player sees "<bot> wants to join your party" (Accept/Decline, `network_messages_party.cpp:135-145`); on accept the party list shows the bot.
- Player invites bot: Party menu, "Join", click the bot (`player_controller.cpp:209-228`).
- Trade: drag an item onto the bot, choose exchange (`dialog_box_npc_action_query.cpp:272-278`), confirm; the bot confirms after a delay.
- Reply: `/to Bot` or speak nearby; a line comes back after a delay.

## 6. 2.20 vs 3.82 (d-055)

Chat gates match 2.20 (2.20 also had a mute). Exchange: 2.20 sent tile + name; 3.82 adds revision confirm and offer freeze (HH-0272), load check (d-127), 4-offer cap. Party (U): 3.82 keeps "a member keeps his party", adds `release_join_request` refusing the requester.

## Proposed design outline

- Session/parser: `chat_line` queue from the 19-byte relay; party state from the party notifies; exchange state (open, partner, revision, offers); senders `send_chat`, `request_party`, `answer_party`, `leave_party`, `confirm_exchange`, `cancel_exchange`.
- Brain `update_social` after `update_survival`: accept invites when enabled, not fighting, out of combat mode, after a sociability-scaled delay; confirm trades once the revision is stable; cancel when hit, overweight or past a timeout; ask to join same-side players or bots on the same spot with a per-target cooldown; leave on spot change or flee; local lines, replies and shouts from bot-chat.json with real-bag placeholders; whisper loop guard between bots; shout pre-check level > 10 and SP >= 5.
- bots.json (d-167): `brain.party`, `brain.trade`, `brain.chat` sections with delays, cooldowns, chances, timeouts and shout kinds.
- bot-chat.json generated when missing, never overwritten: `local`, `replies` (greeting, trade_thanks, party_thanks, unknown), `shouts` (sell, buy, party, help), placeholders `{item} {price} {spot} {level} {me} {name}`, lines <= 90 characters.
