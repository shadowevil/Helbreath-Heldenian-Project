# HH-0649 bot swarm - research facts (researcher, 2026-12-05)

Rulings covered: d-147..d-152 + "add a secret". Separate bot-host program on the server machine; server bot socket, loopback peer AND shared secret; bots are real saved bot-NNNNNN accounts; sine-wave population; log out indoors; bots.json. Tags: V verified (read), L located, G guess. Over the 1200-word target because six rulings widened the scope.

## 1. Network layer for the bot-host
- Reusable, render-free: frame [key:1][size:2][payload] and cipher, shared/net/asio_socket.h:165-199 (V); packet structs shared/packet/*.h, ids shared/net/net_messages.h (V); build proof in shared version.h/version.cpp (build-proof.md, V doc).
- Not reusable as-is: client/net_link.cpp:6-11 pulls game.h, window.h, login_session.h (V). Copy its one-thread design (net_link.h:1-15) into a bot-host net library (G).
- Logging: CLAUDE.md limits log.h to Client and Server; a third program needs a ruling (Q4).

## 2. Login flow, gates, limits
- One message per login connection, then closed (msg_dispatch.cpp:321-322, V). LoginRequest (packet_login.h:14-27) -> char list; new connection PacketRequestEnterGame (90-102) -> EnterGameResponseData with m_game_listen_ip/port (login_server.cpp:1305-1314, V) and a pending_game_entry keyed account+char+IP+password hash, 60 s TTL (game.h:332-344, V).
- Game port: RequestInitPlayer must match that entry incl. IP (login_server.cpp:1612-1639, V); takes over any session of the account (1657-1673, V); then RequestInitData; nothing else before init data (msg_dispatch.cpp:132-143, V). CommandCheckConnection keepalive with a clock that never runs ahead of the server (connection_monitor.cpp:343-367, V); idle timeout on m_time (79-86, V).
- Gates: protocol_version always; build token only on a Release server; one ClockSkew retry (build-proof.md, V doc). A bot-host built with the server shares the channel seed and Build ID (build-proof.md:49-58, V doc).
- Limits a localhost bot-host hits: game port counts the new client itself, so totalip > 9 allows 9 per IP, refuses the 10th (login_server.cpp:1480-1505, V). Account creation 5 per 10 min, failed logins 10 per 30 s per address (login_attempts.h:22-23; login_server.cpp:326, 990, V). Admins are IP-pinned (1701-1725, V): never make a bot admin. Sustained short packets kick (packet_guard.cpp:51-56, V); motion pacing is enforced (action_def.h:150-163, V).

## 3. bot-NNNNNN accounts and characters (d-148)
- "bot-123456" is 10 chars = the max (credential_rules.h:14, V) but creation refuses it: names are ASCII letters/digits only (credential_rules.h:24-27, 88-102; login_server.cpp:970, 509, V). Login/enter/delete do not apply the rule (credential_rules.h:11, d-093/094, V); account_name_text only lowercases (wire_text.h:24-32, V). So players can never create bot- (reserved), but a stored bot- account could log in from a normal client unless refused.
- Hyphen is safe in the unsaved-sessions file: fixed binary name fields (unsaved_file.cpp:75-96, V).
- Characters: letters/digits only, globally unique (login_server.cpp:532, V), 4 per account (net_constants.h:29, V); stat total, look, class checked (472-559, V). Create via the protocol (CreateCharacterRequest) on the bot channel.
- Passwords: salted hashes (login_server.cpp:1029-1037, V); derive per bot as HMAC(secret, account) encoded to 8-10 printable chars (credential_rules.h:107-121, V). Email must be non-empty (login_server.cpp:982, V).
- player.db (ro): accounts(account_name, password_hash, password_salt, email, created_at, password_changed_at, last_ip); characters(... map_name, map_x, map_y ...); database_environment row DEV (V). No ranking code found (V negative). Each connect logs one line (login_server.cpp:1514, V).

## 4. Capacity and bug signals
- MaxClients 2000 (game.h:73), tick 20 ms (wmain.cpp:423-433; global_def.h:8), msg queue drained per tick (game.cpp:316-320) (V). Broadcasts walk all online clients (entity_stream.cpp:269, 596-770), party/chat scan MaxClients (party_manager.cpp:180..676; chat_handler.cpp:211) (V): O(events x online); 200 unmeasured (G: fine). Autosave per client per m_autosave_interval (connection_monitor.cpp:116-121, V).
- Signals: logistics.db audit_events(logged_at, channel, level, message), security channel (server_log_channels.h:11; logistics_log.cpp:167, V); game/server/gamelogs/*.log incl. hackevents, player_trade (V).

## 5. Gameplay surface
| action | request | handler | outcome |
|---|---|---|---|
| walk/run/attack/pickup/cast | CommandMotion Move/Run/Attack/GetItem/Magic (action_def.h:150-163) | action::client_motion_handler (msg_dispatch.cpp:209) | ResponseMotion, EntityUpdates (net_messages.h:33-34) |
| spell | CommonType::Magic | client_common_handler.cpp:799 | MagicEffectOn/Off, Mp |
| party | RequestPartyInvite/AcceptJoinParty/PartyLeave (net_messages.h:141-144) | client_common_handler.cpp:606-620, 815 | QueryJoinParty, Party, PartyMember(s) (249-271) |
| trade | ExchangeItemToChar, set/confirm/cancel_exchange_item | client_common_handler.cpp:634-652, 779 | OpenExchangeWindow, ExchangeItemComplete; 3 per 10 s (d-120) |
| shop | MSGID_REQUEST_SHOP_CONTENTS, ReqPurchaseItem, ReqSellItem(+Confirm) | msg_dispatch.cpp:256; client_common_handler.cpp:706-765 | ItemPurchased, SellItemPrice |
| bank | GiveItemToChar to warehouse NPC (G); RequestRetrieveItem | client_common_handler.cpp:771; msg_dispatch.cpp:171 | ItemToBank, ResponseRetrieveItem |
| chat | CommandChatMsg | msg_dispatch.cpp:223 | chat |
| door | RequestTeleportAuth then RequestTeleport | msg_dispatch.cpp:179-195 | map change |
| war | RequestSelectCrusadeDuty, RequestHeldenianTp* | client_common_handler.cpp:590; msg_dispatch.cpp:235-245 | Crusade*/Heldenian* |
| status | - | - | Hp, Mp, Sp, Exp, Killed, LevelUp, ItemObtained, NoticeMsg |

## 6. Setup tools
- GM: event (crusade/heldenian), spawn, goto, come, createitem, giveitem, regen, saveall (game_chat_command.cpp:113-131, V); console: broadcast, giveitem, reload, setadmin, saveall, unsaved (server_command.cpp:91-105, V). Debug-only registration precedent #ifdef DEF_CLAUDE_TESTING (game_chat_command.cpp:128-131, V). Tester menu TESTER_ONLY (build_flags.h:10) is refused by TEST/PROD builds (environments.md item 6, V doc). agent_mcp drives real debug clients only (README.md:1-40, V) - for watching bots.

## 7. Rejected: in-server fake clients
- Inbound seam m_msgQueue.push (msg_dispatch.cpp:36-38, V); ~140 send_msg sites funnel to ASIOSocket::send_payload (asio_socket.cpp:648, V). Feasible; rejected by d-150.

## 8. Logout, buildings, resume, risks (d-149)
- The client sends no logout message: at count 0 it closes the game link (client/screen_on_game.cpp:341-349, V; 11 s count, screen_on_game_hotkeys.cpp:214-217, V). The server then runs forced_logout::begin: not hurt in the last 10 s and not taken over -> leave -> delete_client with save (forced_logout.cpp:263-282, 109-122; is_fighting 54-57, V). Hold/poison lock re-login (forced_logout.h:20-25, d-119). Bot: inside the building, untouched 11+ s, close the socket.
- Resume: saved map_name/map_x/map_y are loaded (player_persistence.cpp:256-271, V); -1,-1 -> initial point (592-594, V). Init data force-recalls from enemy towns and jails (init_data.cpp:320-395, L): logout buildings must be in the bot own town.
- Buildings: no indoor flag. world.db maps: fixed_day_mode=1 marks indoor maps (gshop_1, wrhus_1, cityhall_1, bsmith_1, cath_1, gldhall_1, arewrhus, _2 twins), but also dungeons (dglv2, toh1, maze) (V ro) - use a curated list. Entrances: map_teleport_locations(map_name, src_x, src_y, dest_map_name, dest_x, dest_y), e.g. aresden 135,129 -> cityhall_1 (V).
- Pathing: none global; server and client step greedily (entity_manager.h:161; player_controller.h:60-70, V). Bot-host needs its own A* over .amd tiles (staged/shared/mapdata, 79 maps; loader server/map.cpp, L), reading .amd and world.db read-only.
- Risks: real rows in player.db (d-148); a bot dupe bug reaches the economy and linked saves (d-120). Cleanup handle account_name LIKE bot-% (FK cascade unverified). PROD: see section 9.

## 9. Admission hook (d-152 + secret)
- Listener: start_listening() wmain.cpp:398-418 makes G_pListenSock/G_pLoginSock and pushes accepted peers to queues; DrainAcceptQueues() wmain.cpp:145-158 hands them to accept_from_async (login_server.cpp:1460) / accept_login_from_async (1438) (V). Add G_pBotSock + G_botAcceptQueue, opened only when bots.enabled.
- One TCP connection per bot session (not a multiplexed socket, which would need section 7 work). Bind 127.0.0.1 AND check the peer is loopback (127.0.0.0/8, ::1) via get_peer_address (login_server.cpp:1451-1452, V) - a mis-set bind still refuses.
- Read point: gate it like msg_dispatch.cpp:132. Bot-port peers enter accept_*_from_async with state awaiting_hello; the server sends BotChallenge {16-byte nonce}; the first message must be BotHello {bot_protocol_version, role login|game, mac = HMAC-SHA256(secret, nonce||role)}; anything else, a timeout, a wrong version or MAC closes, one capped security line (refusal_log_limiter, msg_dispatch.cpp:51-55, V). The login one-message rule counts after the hello.
- Secret: 32 random bytes from std::random_device (precedent login_server.cpp:1741-1750, V), hex, written atomically on first start with bots.enabled when absent. Recommended home: its own file game/server/bots/bot_secret.key, added to deploy.py PROTECTED_FILES (deploy.py:85-93, V) - kept out of server.local.json because the config system writes commented templates and logs config file names; whether it logs values is unverified. (Alternative: a bots.secret key in server.local.json, already protected, deploy.py:90, V.) Never committed (game/ is gitignored), never printed or logged, as the release seed rule. The bot-host reads the file path named in bots.json. Only the MAC crosses the wire; compare it constant-time like digests_equal (login_server.cpp:1760-1766, V). Refuse on either failure (loopback, MAC).
- Versioning: players never see these messages, so protocol_version stays (CLAUDE.md); bot_protocol_version in the hello. Normal LoginRequest/EnterGame gates stay unchanged.
- After the hello the socket is a normal login or game connection with flags LoginClient::is_bot_channel, CClient::m_is_bot_channel, pending_game_entry::is_bot; same handlers, same saves (save_player_data, login_server.cpp:1332, V; d-148).
- Flag-driven exceptions (login_server.cpp): skip the per-IP game cap (1494-1505) and creation limiter (990); bot connection create_new_account accepts only ^bot-[0-9]{6}$ (970); refuse bot- accounts on normal connections and non-bot accounts on bot connections at request_login, request_enter_game, request_init_player; is_bot must match at consume_game_entry (1629). EnterGameResponseData (1305-1307) must carry the bot port on a bot login, or the bot-host ignores it.
- Never ships on: bots.enabled default false; refuse to open the listener when player.db database_environment.channel = PROD (V row DEV).
- Note: d-147 text still says bots "run inside the server"; d-150/d-152 superseded that.

## bots.json
- d-006 pattern (generated with defaults on first run, persisted, deploy never overwrites; build-layout.md d-005/d-006; build.md:67). Location: game/server/bots/bots.json, added to deploy.py protected paths. Server-side keys (bots.enabled, bots.port) stay in server.local.json; the secret in bot_secret.key. bots.json holds only bot-host settings.
- Shape: server{host 127.0.0.1, port, secret_file "bot_secret.key"}; accounts{prefix "bot-", digits 6, first 1, pool 300}; population{min 20, max 200, period_minutes 1440, phase_minutes 0, jitter 0.1, max_logins_per_minute 10}; behaviours[{name hunter|pvp|trader|shopper|banker|chatter|partier|crusader, weight, maps[], level_range}]; logout{buildings[...], idle_seconds 12, finish_task_max_seconds 600}; reports{dir "reports", bugs "bot_bugs.jsonl", watch_audit true}; safety{allowed_channels [DEV, TEST]}.

## Recommended architecture
- sources/bot_host/: C++20 program on shared/ only (frame, packets, version proof), its own net thread modelled on net_link.
- Server hook only: loopback bot listener, nonce + HMAC hello with a generated secret, flags into the normal login/game path.
- Bots speak the exact player protocol; no server-side bot logic; real saves (d-148).
- World from read-only .amd + world.db; own A*; doors from map_teleport_locations.
- Scheduler: target = mid + amp*sin(2pi(t+phase)/period); surplus bots finish the task, walk to the nearest own-town building, idle 11+ s untouched, close.
- Bug reports: refusals, rejects, kicks, stuck/desync, plus audit_events and gamelogs tails, into reports/.
- PROD guard on both sides (listener refuses PROD; bots.json allowed_channels).

## Open questions for the user
1. Bots on TEST as well as DEV, or DEV only?
2. Bot character name pattern (no hyphen allowed; players see it)?
3. May bots trade/party/PvP with real players, given real and linked saves?
4. Logging for a third program: extend the log.h rule to bot_host?
5. Bot bug reports: files under game/server/bots/reports, or auto-filed HH- tickets?
