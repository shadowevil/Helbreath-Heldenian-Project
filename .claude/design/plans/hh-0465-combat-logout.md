# HH-0465: leaving a fight by logging out

_Proposal 1, 2026-11-30 (server editor). By reading unless marked. Nothing is edited. Authority A4; d-100 approved "the character stays in the world 10 s after its last damage", and d-100 also says no limit may reach honest play. A lost connection is honest, and the server cannot tell it from a deliberate one._

## Today

- **Any closed socket removes the character at once**: `DrainErrorQueue` (wmain.cpp 141) calls `delete_client`. The 11 s logout countdown is the client's (screen_on_game.cpp 365-383) and so are its cancels; there is no logout message.
- **At least these let a player cause the same at will**, so closing only the socket path moves the exploit (other `delete_client` callers are not classified yet):
  1. a malformed packet (`packet_guard.cpp` 56), a wrong connection check (connection_monitor.cpp 350), a second init-data request (msg_dispatch.cpp 67), sustained speed violations (action_pipeline.cpp 135), standing up on an owned tile (575), two skill messages (connection_monitor.cpp 206);
  2. logging in again with force: `request_enter_game` (login_server.cpp 1219) saves and deletes the old session **before** the new one connects. A client that stops there has left the fight;
  3. the same at `request_init_player_handler` (1492): the old session is gone and the new one is loaded, but it gets its tile only at RequestInitData (init_data.cpp, `set_owner`). Stopping between the two leaves no body;
  4. logging in to another character of the account, by 2 or 3.
- A pulled cable already keeps the character up to 30 s (`client_timeout_ms`).

## Originals

| | 2.20 (hg220 Game.cpp) | 3.82 (g382.cpp) |
|---|---|---|
| Socket closed | `DeleteClient` at once (476-509) | closed (428-436), last damage 800 ms to 10 s old: "Logout hack" line, then `DelayedDeleteClient`; otherwise at once |
| Delay | none | fixed 5000 ms from the close (2328-2343); no client messages (12563), no timeout, no teleport (21510), and `DeleteClient` does nothing meanwhile (2354) |
| Socket error, oversize message | at once (same) | hack-log line, then **at once** (403-422) |
| Damage under 800 ms old | at once | **at once** (the condition is `> 800`) |
| Timeout | at once (3856) | at once (4235) |
| Damage counted | no stamp exists | every source, NPCs included |

So the rule is a 3.82 update of the 2.20 disconnect (d-055), approved by d-100. Not copied: the 800 ms hole, the error and oversize holes, the word "hack", the 5 s. 3.82's login side was not read.

## Design

**1. State.** `CClient::m_detached_at` (optional time) and `m_last_combat_damage_time`. `player_session::disconnect(game, client_h)` replaces `delete_client` at the places above: it *detaches* when the character is init-complete, has a tile, is alive, is not in GM mode and its last counted damage is under 10 s old; otherwise it calls `delete_client` as today.

**2. Detach.** Clear the exchange and the fishing engagement; end a spell being cast; clear the `m_connection_id`, so queued messages and late socket errors of the old connection are dropped (msg_dispatch.cpp 97 and `DrainErrorQueue` compare it); put the socket in *discard* and `close_async` it. Party, summons, effects, poison, regeneration, autosave and targeting stay as they are. Nothing is announced.

*Discard:* `m_socket` cannot become null (158 measured direct sends). After `close_async` the send path falls back to the synchronous send, which fails, and about 60 callers then call `delete_client`: the wait would end at the first hit. So `ASIOSocket` gets `discard_sends()`: `send_payload` then returns the size and sends nothing.

**3. End.** Every game tick (not the 3 s connection loop): `delete_client(save, notify)` when 10 s have passed since the last counted damage, when dead (on the tick after the kill has finished, so drops, PK count and the dead relocation are the usual ones), or at the cap (decision 2). HH-0505's park applies to that save like any other. The bisle lock of msg_dispatch 67 is remembered and applied there.

**4. Immediate as today:** GM and admin disconnect, shutdown and restart, a failed init, `check_character_data`, and every fault of the server itself. It is still in `m_client_list`, so `save_all_players` and the stop need no change. The timeout, idle log and AFK test skip it.

**5. Coming back (the honest case).** Always admitted, at once, without the AccountInUse question when the session is detached.
- `request_enter_game` no longer deletes a session in a fight. With force on a *connected* one it detaches it, so hole 2 is closed for both.
- `request_init_player_handler` does not take it over either: it answers, and the connection waits with the names in **separate pending fields**. `m_account_name` and `m_char_name` are set only by the load: both takeover loops match and save by them, and an unloaded character must never be saved over the real row (the HH-0176 guard). The name-in-use loop skips the account's own body.
- **RequestInitData takes over in one step** (its init-complete refusal admits a pending connection): save the old session (a failed save refuses, as HH-0503), delete it, load, place. The load moves out of `init_player_data` for this case only, so the ResponseInitPlayer send becomes its own function. If the body died or left meanwhile, the load finds its final rows. **Protocol unchanged**; only the hunger and quest notices of the load now come after ResponseInitPlayer instead of before it (the client's handling is to be checked).
- `m_last_combat_damage_time` is copied to the new session, or a second disconnect would be instant. `m_last_damage_taken_time` too (recall lock).
- HH-0505: the blocked gate in `load_player_data_from_db` still runs last. An entry record lives 60 s, longer than the wait.

**6. Another character of the account** while the body stands (hole 4): the enter-game answer is held until the body has left, instead of refusing (decision 3). The login client is excepted from `login_first_message_timeout`. An account never has two *loaded* sessions, which HH-0505's account key needs.

**7. Log:** a normal line at detach and at the end; no security channel.

**What an honest player notices:** after a fight, a lost connection can cost a death it did not cost before. That is the approved rule; decisions 1 and 2 keep it to fights that another player is in. Nothing in play is refused, and the client's own countdown (11 s) is longer than the 10 s.

## Files

- **Server:** `player_session.*` (disconnect, detach, tick), `client.h/.cpp`, `game.cpp/.h`, `game_timer.cpp`, `action/reactions.cpp` (stamp), `login_server.*` (both takeovers, the held answer), `player_persistence.*` and `init_data.cpp` (late load), `wmain.cpp`, `connection_monitor.cpp`, `packet_guard.cpp`, `msg_dispatch.cpp`, `action/action_pipeline.cpp`.
- **Shared owner:** `net/asio_socket.*` (`discard_sends`).
- **No client change. Server-only, no protocol or database change.**
- **Order:** after HH-0505 A (it holds `login_server.*`, `game.*`, `player_persistence.*`, `wmain.cpp`) and HH-0451 (`player_session.*`, `client.*`). Part 1: detach, tick, callers. Part 2: the takeovers. **They ship together**; each is reviewed (Opus). Every `delete_client` caller (87 lines measured, definition included) is listed in the review as *player-caused*, *operator* or *server fault*.

## Tests

The Coordinator's server, agents' clients; d = seconds after the last hit by a player.

1. Close at d 0.1, 1, 9: stays until d 10, still hit, drops and kill credited if killed. At d 11: leaves at once. A logout by the countdown: leaves at once.
2. Each entry of holes 1 to 4 during a fight, hole 3 with a raw client that stops after init player: the body stays.
3. Kill it while detached: dead relocation and items as for a connected player, no second death, saved once.
4. Relog at d 2 with the same client and with another: no prompt, same place, HP as the body had, no moment without a tile (an observer client watches); then close again at once: it stays until d 10 of the *first* hit.
5. Relog refused by a failed save (HH-0505 trigger): the body stays, then parks.
6. Another character at d 2: held, then admitted when the body leaves.
7. Detach in a trade, casting, fishing, in a party, with summons, on a fight map, at a crusade forced recall, at a GM kick, at `shutdown`, at a kill -9.
8. Slot reuse: 200 detaches, then 200 logins: no message or error of an old connection reaches a new one.
9. PvE: close while hit by monsters only (as decided). Honest: cable pulled (30 s timeout) after and during a fight.
10. Windows and Linux; a send to a detached client from every notify sender returns success and never deletes.

## Decisions (the user's)

1. **Which damage holds the character?** The approved text says "its last damage", which includes monsters (3.82 too). *Recommended:* only damage by another player, their summons, spells or fields. Escaping a monster wrongs nobody, and it spares the lost connection while hunting. (Poison and field ticks need their caster as source; where the event has none, the hit that placed it counts.) If not answered: as approved, any damage.
2. **Does a new hit restart the 10 s?** Read literally yes, so a body without a player can be held until it dies. *Recommended:* yes, with a cap of 30 s from the disconnect. Without the restart a player could close at 9 s of the timer and lose nothing; without the cap a strong character with a dead line stays as long as anyone hits it.
3. **Another character during the wait:** hold the login (at most the cap) or refuse with "account in use"? *Recommended:* hold; a refusal would reach honest play.
4. **A relog sheds Hold and poison** (they are not stored). Today it also leaves the fight; here it would become a cleanse in place. *Recommended:* carry hold, paralysis and poison with their remaining time to the new session on a takeover in a fight; potion and buff effects as today.
5. **A notice** to the attackers? *Recommended:* none; it would mark a helpless target.
