# HH-0465: leaving a fight by logging out

_Built in a snapshot, 2026-11-30 (server editor), after d-119 with the user's "The forced logout cannot be canceled" and "This is fine" (to B). Second version: after the security review's FAIL the own-body takeover is gone, by d-119's "unable to login for the remaining duration". Staged as patches in `.claude/scratch/editor/hh0465`, nothing live. "Body": a character still in the world after a forced logout._

## Today

- **Any closed socket removes the character at once** (wmain.cpp), and sheds every effect; none is stored. So does each kick a player can cause.
- The 11 s logout countdown is the client's alone: no message tells the server.

**2.20**: at once on every path (hg220 Game.cpp 476-509, timeout 3856). **3.82** (g382.cpp): a *closed* socket with damage 800 ms to 10 s old stays 5 s, deaf and mortal (428-436, 2328-2354); error, oversize, timeout: at once. Immunity and refused logins are in neither: new, by d-119.

## Design

**1. Voluntary logout** (client). Any hit (`entity_updates.cpp react_to_hit`, so one of 0 damage or healed in the same message too), any move and an effect that lands cancel the countdown. It is refused while held, paralysed or poisoned, with a line naming the effect. A countdown that ran out leaves no body, as it had no hit for 11 s.

**2. A forced logout** (`hb::server::forced_logout::begin`, instead of `delete_client`). The character becomes a body when it is loaded, alive, no GM, and was damaged under 10 s ago by **any** cause (a new `m_last_hurt_time`: poison, fields, spikes and curses too; `m_last_damage_taken_time` knows swings and spells only and feeds the motion refund and the recall, so it stays). It stands until that damage is 10 s old. **Nothing cancels, ends or extends that time**: no hit, no move, no login. Only its death and the server's own stop come before it. Otherwise it leaves at once, with section 5.
- Exchange, fishing, skill and the cast in progress end. `m_connection_id` becomes 0, so late messages drop: it cannot move. Teleports, forced recall, gifts and trades skip it.
- Pretend Corpse (skill 19) is kept: a body cannot get up, and cleared it would lie on the tile's dead layer as nobody.
- The socket is closed and *discards* (`ASIOSocket::discard_sends`): `m_socket` cannot become null (158 direct sends, measured), and a failed send makes the caller delete the client.
- Nothing is announced; attackers see it stand, then leave through `delete_client`, with HH-0505's park and HH-0514's group save.

**3. Who is immune** (B):

| Path | What the server sees | Result |
|---|---|---|
| Shutdown, restart | `m_on_exit_process` | all immobile and immune until removed; no body, no lock |
| Line lost (cable, wifi, power) | 30 s of silence, or a socket *error* after 15 s of silence (shorter could be prepared: block the acknowledgements, play on, go silent for the last moments) | immune body. **Until noticed, an ordinary mortal player** |
| Client closed, killed, crashed; router RST | FIN or RST from a line that still talked | mortal body |
| Kick he caused (bad packets, speed, full send queue) | its own call | mortal body |
| A forced login to a session that fights or is held, paralysed or poisoned | its own call | mortal body; with an effect but no damage it stands 10 s from then. A calm session is taken over as today |
| GM disconnect, server fault, failed init | its own call | gone at once, no lock |

Killed, crashed and closed cannot be told apart. Nor do the error events, so `m_time` decides. Error codes on real hardware are unverified.

**Accepted limits:** a system that gives up a dead line before 15 s makes an honest loss mortal (live test: a pulled cable on the production system). A full send queue stays mortal, though a really lost line in a crowd can fill it first. It can be forged by not reading, so it must not give immunity. The handlers' failed-send branches are unchanged: with asynchronous sends an open socket does not reach them.

An **immune** body has no summons, is hunted by nothing, and neither regenerates nor loses to poison. A **mortal** one keeps its summons, regeneration and ticks; its death gives the usual kill and drops (its own PK kills jail it as usual), and it then leaves without a lock.

**4. The one predicate, `is_untouchable`** (an immune body, or anyone while the server stops).
- **HP has one door**: only `action/health.cpp` writes a player's `m_hp` (measured). A loss there does nothing and emits no hit. `client_killed_handler` returns at once, as some callers kill without asking for HP.
- **Effects**: every harmful one passes `check_resisting_magic`, `_ice` or `_poison_success`, which resist for the untouchable; weapon paralysis, Inhibition and Polymorph are guarded directly. **Sites that end or reschedule one** (walked twice): Cancellation, the poison cure, detect invisibility (spell, NPC spell, detector), fields and the crusade meteor are guarded. Since S5 (staged) it takes no buff, heal, summon, party request or shared credit either. A later site that skips the resist roll is not covered.
- **Commands** made for GMs but opened below GM level do nothing while the server stops: none moves or heals.
- **The rest** (wear, SP and MP drains, knockback, the attacker's gains): the GM-mode target tests become the predicate.

**5. Effects when a character leaves.** They end; *that character's* login is refused for what remained, counted from **when it leaves** (effects can land on a mortal body, so the disconnect is too early): the longer of the hold (its MagicRelease event's due time: hold, paralysis, weapon paralysis) and poison. Poison has no end: each tick may cure it with (skill 23 - 10 + resistance)%, at least 10%. The same rolls are made, capped at 60 s. A hold without a release event locks for 50 s. A second RequestInitData no longer removes the events. Kept in memory, pruned on the tick, cleared by character deletion.
- *Told:* with protocol 6 the existing "The server could not finish this. Try again later."; with the protocol 7 patch "Still held or poisoned. Try again in N s." (`PacketLogEnterRefused`, reason 12).

**6. Coming back.** A login to any character of the account, the body's own included, waits until the body has left, then loads from the database as any login; then the lock refuses the one character.
- The enter-game request is held (`held_login`) after the password check, and handled again when the body has left. It expires after 60 s and with a changed password; a newer one of the account replaces it; each is answered before it is closed. Its password is in memory for that time. The client shows its waiting box, with Esc from 7 s on.
- A forced login against a connected session that fights or is affected makes that a body and waits. Without force the player is asked first, as today.
- RequestInitPlayer refuses a connection whose account has such a session or whose character is locked, and never touches that session. A connection is bound once: a second RequestInitPlayer does nothing. RequestInitPlayer and RequestInitData change nothing before their size is checked.

## The user's picks, one line each

| Pick (d-119 does not say) | Line |
|---|---|
| Body time 10 s (ruled) | `forced_logout.h` `body_ms` |
| Poison refuses a login at most 60 s | `forced_logout.h` `poison_lock_cap_ms` |
| A hold without a release event locks for 50 s | `forced_logout.h` `hold_lock_default_ms` |
| A login waits for a body at most 60 s | `forced_logout.h` `held_login_ms` |
| Silence that makes a socket error a lost line: 15 s | `forced_logout.h` `silent_line_ms` |
| X and Alt+F4 in a fight still start the countdown, effects do not oppose them (the body and the lock follow) | `screen_on_game.h` `effect_refuses_window_close` |

**Not one line:** a restart drops the locks. They are only in `login_locks`; keeping them needs a stored column and a schema release.

## Where it hits honest play (d-100)

A client crash or a router RST in a fight is a mortal body for up to 10 s, against at once today. Poisoned and gone: up to 60 s out of the game, plus the body's time. A reconnect in a fight waits out the body, up to 10 s; today it is at once. Nothing else is refused or slowed.

## Conflicts

Based on live with HH-0451 (committed) and layer A (HH-0505). Layer B merges without a conflict (`git merge-file`). Layer C (HH-0514) has no code yet; it shares `login_server.*`, `game.h`, `client.h`, `item_manager.cpp`, `magic_manager.cpp`, `connection_monitor.cpp`, `wmain.cpp`, so one after the other. For C: a body is a loaded session whose sends do nothing.

## Files

Server: new `forced_logout.*`; `player_session.*`, `client.h`, `game.h`, `game_timer.cpp`, `wmain.cpp`, `action/health.cpp`, `action/scheduler.*`, `action/action_pipeline.cpp`, `combat_manager.*`, `magic_manager.cpp`, `entity_manager.cpp`, `item_manager.cpp`, `delay_event_manager.h`, `teleport_handler.cpp`, `login_server.*`, `connection_monitor.cpp`, `packet_guard.cpp`, `msg_dispatch.cpp`, `server_command.cpp`, `action/reactions.cpp`, `dynamic_object_manager.cpp`, `game_chat_command.cpp`, project files. Shared: `net/asio_socket.*`. Client: `screen_on_game.*`, `screen_on_game_hotkeys.cpp`, `dialog_box_sys_menu.cpp`, `game.cpp`, `network_messages_skills.cpp`, `entity_updates.cpp`, `lan_eng.h`. Protocol 7: `net_messages.h`, `packet_login_response.h`, `login_server.cpp`, client `login_result.h`, `overlay_log_res_msg.cpp`, `lan_eng.h`. Reviewed (Opus).

## Tests

1. Countdown: move, hit, 0-damage hit, hit and heal, each effect before and during; X and Alt+F4.
2. Every row of section 3, damage 1, 9 and 11 s old; a frozen client; a router RST.
3. An immune body against every damage cause, effect, drain, knockback, teleport, NPC, summon and kill path: HP, MP, SP, wear, effects and place unchanged, nothing credited.
4. A mortal body: hit, held and killed; its time unchanged by hits.
5. Locks: each effect, poison rolls, dead, other character, deletion, park.
6. Coming back, as section 6. Run in `t_f1f2.cpp`, a hand-made client on the real server objects without a server; `mutants.py` beside it.
7. 200 bodies then 200 logins (slot reuse). Windows and Linux.
