# HH-0465: leaving a fight by logging out

_Built in a snapshot, 2026-11-30 (server editor), after d-119 with the user's "The forced logout cannot be canceled" and "This is fine" (to B). Staged as patches in `.claude/scratch/editor/hh0465`, nothing live. "Body": a character still in the world after a forced logout. Nothing has been run; behaviour is by reading._

## Today

- **Any closed socket removes the character at once** (wmain.cpp), and sheds every effect; none is stored. So does each kick a player can cause.
- The 11 s logout countdown is the client's alone: no message tells the server.

**2.20**: at once on every path (hg220 Game.cpp 476-509, timeout 3856). **3.82** (g382.cpp): a *closed* socket with damage 800 ms to 10 s old stays 5 s, deaf and mortal (428-436, 2328-2354); error, oversize, timeout: at once. Immunity and refused logins are in neither: new, by d-119.

## Design

**1. Voluntary logout** (client). Any hit (`entity_updates.cpp react_to_hit`, so one of 0 damage or healed in the same message too), any move and an effect that lands cancel the countdown. It is refused while held, paralysed or poisoned, with a line naming the effect. A countdown that ran out leaves no body, as it had no hit for 11 s.

**2. A forced logout** (`hb::server::forced_logout::begin`, instead of `delete_client`). The character becomes a body when it is loaded, alive, no GM, and was damaged under 10 s ago (`m_last_damage_taken_time`, all damage). It stands until that damage is 10 s old. **Nothing cancels, ends or extends that time**: no hit, no move. Only its death and the player's own return (section 6) come before it. Otherwise it leaves at once, with section 5.
- Exchange, fishing, skill and the cast in progress end. `m_connection_id` becomes 0, so late messages drop: it cannot move. Teleports, forced recall, gifts and trades skip it.
- The socket is closed and *discards* (`ASIOSocket::discard_sends`): `m_socket` cannot become null (158 direct sends, measured), and a failed send makes the caller delete the client.
- Nothing is announced; attackers see it stand, then leave through `delete_client`, with HH-0505's park and HH-0514's group save.

**3. Who is immune** (B):

| Path | What the server sees | Result |
|---|---|---|
| Shutdown, restart | `m_on_exit_process` | all immobile and immune until removed; no body, no lock |
| Line lost (cable, wifi, power) | 30 s of silence, or a socket *error* after 5 s of silence | immune body. **Until noticed, an ordinary mortal player** |
| Client closed, killed, crashed; router RST | FIN or RST from a line that still talked | mortal body |
| Kick he caused (bad packets, speed, full send queue) | its own call | mortal body |
| His own forced login against a fight | its own call | mortal body, which he takes over |
| GM disconnect, server fault, failed init | its own call | gone at once, no lock |

Killed, crashed and closed cannot be told apart. The error event alone does not tell a lost line (Windows reports some as a local abort), so the silence of `m_time` decides. Error codes on real hardware are unverified. Failed sends inside handlers leave at once as today: the next socket event is not seen first.

An **immune** body has no summons, is hunted by nothing, and neither regenerates nor loses to poison. A **mortal** one keeps its summons, regeneration and ticks; its death gives the usual kill and drops, and it then leaves without a lock.

**4. The one predicate, `is_untouchable`** (an immune body, or anyone while the server stops).
- **HP has one door**: no server code writes a player's `m_hp` outside `action/health.cpp` (measured). A loss there does nothing and emits no hit. `client_killed_handler` returns at once, as some callers kill without asking for HP.
- **Effects**: read at all 36 write sites, every harmful one first passes `check_resisting_magic`, `_ice` or `_poison_success`, which now resist for the untouchable. The exceptions are guarded directly: weapon paralysis, Inhibition, Polymorph. Buffs are not blocked. A site added later that skips the resist roll is not covered.
- **The rest** (wear, SP and MP drains, knockback, the attacker's gains): the GM-mode target tests become the predicate.

**5. Effects when a character leaves.** They end; *that character's* login is refused for what remained, counted from **when it leaves** (effects can land on a mortal body, so the disconnect is too early): the longer of the hold (its MagicRelease event's due time: hold, paralysis, weapon paralysis) and poison. Poison has no end: each tick may cure it with (skill 23 - 10 + resistance)%, at least 10%. The same rolls are made, capped at 60 s (uncapped at 10%: mean 120 s, one in 20 over 336 s, derived). Kept in memory, pruned on the tick, cleared by character deletion.
- *Told:* with protocol 6 the existing "The server could not finish this. Try again later."; with the protocol 7 patch "Still held or poisoned. Try again in N s." (`PacketLogEnterRefused`, reason 12).

**6. Coming back.** The lock is checked after the password and again at RequestInitPlayer and RequestInitData.
- **The same character** may always take back his own body, without the prompt, and keeps the hold, the poison and its tick time, and the damage time. It happens in the one call of RequestInitData, so that an attacker's target never vanishes between two steps; until then the new connection's names are kept apart (`pending_bind`), so that an unloaded character is never found or saved (HH-0176). A forced login against a *connected* session in a fight or under an effect makes that a body first.
- **Another character of the account** waits: the enter-game request is held (`held_login`) and answered when the body has left. The password of a held request is in memory for that time.

## The user's picks, one line each

| Pick (d-119 does not say) | Line |
|---|---|
| Body time 10 s (ruled) | `forced_logout.h` `body_ms` |
| Poison refuses a login at most 60 s | `forced_logout.h` `poison_lock_cap_ms` |
| Own body may be taken over while held or poisoned; it keeps the effect | `forced_logout.h` `own_body_takeover_with_effect` (false: refused until the body has left and the lock is over) |
| Silence that makes a socket error a lost line: 5 s | `forced_logout.h` `silent_line_ms` |
| X and Alt+F4 in a fight still start the countdown, effects do not oppose them (the body and the lock follow) | `screen_on_game.h` `effect_refuses_window_close` |

**Not one line:** a restart drops the locks. They are only in `login_locks`; keeping them needs a stored column and a schema release.

## Where it hits honest play (d-100)

A client crash or a router RST in a fight is a mortal body for up to 10 s, against at once today. Poisoned and gone: up to 60 s out of the game, plus the body's time. Nothing else is refused or slowed.

## Conflicts

Based on live with HH-0451 (committed) and layer A (HH-0505). Layer B merges without a conflict (`git merge-file`). Layer C (HH-0514) has no code yet; it shares `login_server.*`, `game.h`, `client.h`, `item_manager.cpp`, `magic_manager.cpp`, `connection_monitor.cpp`, `init_data.cpp`, `wmain.cpp` and `player_persistence.*`, so one after the other. For C: a body is a loaded session whose send does nothing; a takeover runs in RequestInitData. The protocol 7 patch goes on top, with the approved protocol 7 step.

## Files

Server: new `forced_logout.*`; `player_session.*`, `client.h`, `game.h`, `game_timer.cpp`, `wmain.cpp`, `action/health.cpp`, `action/scheduler.*`, `action/action_pipeline.cpp`, `combat_manager.*`, `magic_manager.cpp`, `entity_manager.cpp`, `item_manager.cpp`, `delay_event_manager.h`, `teleport_handler.cpp`, `login_server.*`, `connection_monitor.cpp`, `packet_guard.cpp`, `msg_dispatch.cpp`, `server_command.cpp`, `player_persistence.*`, `init_data.cpp`, project files. Shared: `net/asio_socket.*`. Client: `screen_on_game.*`, `screen_on_game_hotkeys.cpp`, `dialog_box_sys_menu.cpp`, `game.cpp`, `network_messages_skills.cpp`, `entity_updates.cpp`, `lan_eng.h`. Protocol 7: `net_messages.h`, `packet_login_response.h`, `login_server.cpp`, client `login_result.h`, `overlay_log_res_msg.cpp`, `lan_eng.h`. Reviewed (Opus).

## Tests

1. Countdown: move, hit, 0-damage hit, hit and heal, each effect before and during; X and Alt+F4.
2. Every row of section 3, damage 1, 9 and 11 s old; a frozen client; a router RST.
3. An immune body against every damage cause, effect, drain, knockback, teleport, NPC, summon and kill path: HP, MP, SP, wear, effects and place unchanged, nothing credited.
4. A mortal body: hit, held and killed; its time unchanged by hits.
5. Locks: each effect, poison rolls, dead, other character, deletion, park.
6. Takeover: own body with each effect, forced from a live fight, body leaving between the two steps, killed between them; another character with and without force, its client closing while it waits.
7. 200 bodies then 200 logins (slot reuse). Windows and Linux.
