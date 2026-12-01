# HH-0465: leaving a fight by logging out

_Proposal 2, 2026-11-30 (server editor), after d-119. By reading unless marked. Nothing is edited. d-100: no limit may reach honest play; a lost connection is honest, and the server cannot tell it from a killed client. "Body": a character in the world whose connection is gone._

## Today

- **Any closed socket removes the character at once** (wmain.cpp 141). The 11 s logout countdown is the client's (screen_on_game.cpp 368); no message tells the server.
- **At least these do the same at will** (the other `delete_client` callers are classified in the review):
  1. kicks a player can cause: packet_guard.cpp 56, connection_monitor.cpp 350 and 206, msg_dispatch.cpp 67, action_pipeline.cpp 135 and 575;
  2. a forced login that stops after `request_enter_game`, which deletes the old session;
  3. one that stops between RequestInitPlayer (old session deleted) and RequestInitData (new one gets its tile);
  4. logging in to another character of the account.
- Leaving sheds every effect; none is stored.

**2.20** (hg220 Game.cpp): at once on every path (476-509, timeout 3856), no damage stamp. **3.82** (g382.cpp): a *closed* socket with damage 800 ms to 10 s old is delayed 5 s from the close (428-436, 2328-2343); messages (12563), teleports (21510) and `DeleteClient` (2354) do nothing meanwhile. Error, oversize (403-422), timeout (4235) and damage under 800 ms: at once. Neither refuses a login for an effect. Not copied: those holes, the 5 s.

## Design

**1. Damage.** All of it: every `on_damaged` (monsters, spells, fields, poison, spikes). It is stamped already (`m_last_damage_taken_time`, reactions.cpp 33); no second stamp.

**2. A body.** `player_session::disconnect` replaces `delete_client` at the socket events, the timeout and list 1. It makes a body when the character is loaded, on a tile, alive, not GM, and damaged under 10 s ago; otherwise it leaves at once (section 5 still applies). Making one: clear exchange, fishing, the cast in progress and `m_connection_id` (late messages and errors then drop, msg_dispatch.cpp 97); set the socket to *discard* and close it. Party, summons, effects, regeneration, autosave stay. *Discard:* the pointer cannot become null (158 direct sends, measured), and a send on a closed socket fails and makes the caller delete the client, so `ASIOSocket::discard_sends()` makes `send_payload` succeed and send nothing.

**3. Its end**, on the game tick: 10 s after the damage (question 1), or dead, on the tick after the kill (usual drops and relocation). Then `delete_client`, with HH-0505's park and HH-0514's group save. **Attackers see the character leave, nothing else**: no notice, and the effects stay visible until it leaves.

**4. Voluntary logout.** Only the client knows of one (Log Out in the system menu), and the server already tells it about hold, paralysis and poison (`m_paralyze`, `m_is_poisoned`). Refused there with a line naming the effect; an effect that lands during the countdown cancels it. A changed client closes the socket instead, which is section 5. X and Alt+F4 start the same countdown (game.cpp 331, screen_on_game_hotkeys.cpp 193): question 5.

**5. Effects at a disconnect or forced client logout.** They end when the character leaves, and *that character's* login is refused for what remained. Lock end = the time of leaving + the longest remaining:
- hold 30 s, paralysis 50 s (last_time), weapon paralysis 10 s (combat_manager.cpp 3069): the trigger time of the MagicRelease event, read before `delete_client_leave_world` removes the events;
- **poison has no end.** Every 12 s it hits and then ends with a chance of (skill 23 - 10 + resistance)%, at least 10%. The remaining time is rolled at leaving with those same rolls (question 2). At 10%: mean 120 s, median 84 s, one in 20 over 336 s (derived).
- Death clears all effects, so no lock. None either at a GM disconnect, shutdown or server fault.

While a body stands with an effect, login is refused as well, until the effect ends on it; what is left when it leaves becomes the lock. So neither path is a cleanse, including for effects that land on the body.

**Where it is stored:** a map in `CGame`, lowercase character name -> end on the steady clock, pruned on the tick and by character deletion. It survives the freed slot, the park and any number of logins, not a restart (question 3). A session that HH-0505 parked is refused by the block first.

**What the player is told:** at the login screen "Your character is still held, paralysed or poisoned. Try again in N seconds." It needs a reply with the seconds: a new `PacketLogEnterRefused` and reason 12 in the protocol 7 step (shared; no extra bump).

**6. Coming back without an effect: one step, no prompt.**
- `request_enter_game`, after the password: **the lock and the effect check come first**, before the AccountInUse prompt and before anything is done to the old session, so a refused login never disturbs it. Then: a body is left standing; a *connected* session in a fight, with force, becomes a body.
- `request_init_player_handler` checks again, then leaves the body too. The connection waits with the names in **separate pending fields**: `m_account_name`/`m_char_name` are set only by the load, because both takeover loops match and save by them (the HH-0176 guard). The name-in-use loop skips the account's own body.
- **RequestInitData takes over in one handler**: check, save the old session (a failed save refuses, HH-0503), delete without a lock, load, place. Never a moment without a body. `m_last_damage_taken_time` is copied, so leaving again at once is not free. The load's hunger and quest notices now follow ResponseInitPlayer (client to be checked).
- **How the two rules fit:** the takeover is for a body *without* an effect, the refusal for one *with*. An effect that lands between the second check and RequestInitData closes the new connection; the body stays, and the player reads the reason at the next try.
- HH-0505's blocked gate still runs last, in the load.

**7. Another character of the account** waits: the enter-game answer is held until the body has left (the login client is excepted from `login_first_message_timeout`). The lock is the character's, so the other one enters then. No account has two loaded sessions.

**8. Immediate as today:** GM and admin disconnect, shutdown, failed init, `check_character_data`. A body is still in `m_client_list`, so the stop and save-all need no change; the timeout, idle and AFK tests skip it. Log: a body made, a body gone, a login refused (capped).

## Where this hits honest play hard (d-100)

- **A lost connection while poisoned:** 2 min out of the game on average without resistance, over 5.6 min for one in 20.
- **Hunting with a bad line:** a body takes the monsters' hits for 10 s or more (question 1) and may die where today it vanishes.
- **Both at once, the worst:** poisoned or held, line lost, monsters around. Today the player is back in seconds. Now the login is refused while the body dies. Question 4.
- **The server has not noticed the loss yet** (30 s timeout): the old session is still poisoned, so the login is refused and the poison goes on.
- Held without damage: a disconnect leaves *at once* and only the lock follows. An attacker who holds first loses the target. That is the ruling as read.

## Files

Server: `player_session.*`, `client.*`, `game.*`, `game_timer.cpp`, new `logout_locks.*` (CMakeLists, Server.vcxproj, filters), `delay_event_manager.*` (remaining time), `combat_manager.*` (poison roll as one function, used by both), `login_server.*`, `player_persistence.*`, `init_data.cpp`, `wmain.cpp`, `connection_monitor.cpp`, `packet_guard.cpp`, `msg_dispatch.cpp`, `action/action_pipeline.cpp`. Shared owner: `net/asio_socket.*`, `net_messages.h`, `packet_login_response.h`. Client: the system menu, hotkeys, effect-on handlers, login reply, `lan_eng.h`. After HH-0505 A/B and HH-0451; with protocol 7. Everything ships together; reviewed (Opus). No database change.

## Tests

1. Close at d (since damage) 0.1, 1, 9: body until d 10, hit, killed with credit; 11: at once. Damage by player, monster, field, poison tick, spike.
2. Holes 1 to 4, hole 3 with a raw client: the body stays.
3. Voluntary logout under each effect, and an effect or a hit during the countdown.
4. Disconnect under each effect, with and without damage: refused with the seconds left, admitted after; poison rolls against the live rates; an effect landing on a body; dead: no lock; GM kick and shutdown: none; other character: admitted after the body.
5. Takeover without an effect: same tile and HP, never without a body (observer client); an effect placed between the steps; the failed save; a forced login refused by an effect leaves the connected session untouched.
6. Trade, cast, fishing, party, summons, fight map, crusade recall, a kill -9; 200 bodies then 200 logins (slot reuse). Windows and Linux.

## Questions (the PM asks)

1. **"It cancels it".** Both readings, not decided here. *(a)* A hit cancels the **logout countdown**: the client already does this (network_messages_stats.cpp 48); for a body the 10 s run from the last hit before the line was lost, and a later hit changes nothing. *(b)* A hit cancels the **running 10 s of the body** too: either they start again from that hit, or the leaving is off until a hit-free 10 s, which is the same thing. Under (b) a body under constant attack stays until it dies (poison alone, every 12 s, does not hold it).
2. **Poison's remaining time:** rolled as above, uncapped, or capped? *Pick:* rolled, at most 60 s.
3. **A server restart drops the locks?** *Pick:* yes; no player causes one, and it takes about as long. Else a column and a schema release.
4. **A body standing with an effect: may its own player take it back, effect included?** *Pick:* yes: it cleanses nothing and removes the worst case above. The ruling as quoted says no.
5. **X and Alt+F4:** voluntary (refused) or a forced client logout (lock)? *Pick:* forced: a window must be closable.
