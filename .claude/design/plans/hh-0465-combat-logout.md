# HH-0465: leaving a fight by logging out

_Proposal 3, 2026-11-30 (server editor), after both d-119 quotes. By reading unless marked. Nothing is edited. "Body": a character still in the world after a forced logout. "Forced" includes a lost connection, as the user was asked._

## Today

- **Any closed socket removes the character at once** (wmain.cpp 141), and sheds every effect; none is stored. So does each kick a player can cause (packet_guard.cpp 56, connection_monitor.cpp 350 and 206, msg_dispatch.cpp 67, action_pipeline.cpp 135 and 575; the other `delete_client` callers are classified in the review).
- The 11 s logout countdown is the client's alone (screen_on_game.cpp 368): no message tells the server.

**2.20** (hg220 Game.cpp): at once on every path (476-509, timeout 3856). **3.82** (g382.cpp): a *closed* socket with damage 800 ms to 10 s old stays 5 s, deaf and **mortal** (428-436, 2328-2354); error, oversize, timeout: at once. Immunity and refused logins are in neither: new, by d-119.

## Design

**1. Voluntary logout** (client). A move and any hit cancel the countdown: both are there (action_handlers.cpp 300-452, reconcile.cpp 305, network_messages_stats.cpp 48), but a hit shows only as an HP drop, so a hit of 0 damage or one healed in the same message is missed: `DamageMove` and the damage motion cancel it too (to be tested). Refused while held, paralysed or poisoned, with a line naming the effect (`m_paralyze`, `m_is_poisoned`); an effect that lands cancels it. A countdown that ran out has had no hit for 11 s, so it never leaves a body.

**2. A body** (`player_session::begin_forced_logout`, instead of `delete_client`): when loaded, on a tile, alive, not GM and damaged under 10 s ago (`m_last_damage_taken_time`, all damage). It stands until that damage is 10 s old: **one fixed time**, as nothing can hit it. Otherwise it leaves at once (section 5 still applies).
- Exchange, fishing and the cast in progress are cleared; its summons are removed (they would fight for an untouchable owner); nothing hunts it (`remove_from_target`, the NPC search skips it as it does GM, entity_manager.cpp 1321).
- `m_connection_id` is cleared, so late messages drop (msg_dispatch.cpp 97): immobile. Forced recall and other teleports skip it (3.82 21510). Regeneration and poison ticks stop.
- The socket is closed and *discards*: `m_socket` cannot become null (158 direct sends, measured), and a failed send makes the caller delete the client. New `ASIOSocket::discard_sends()`.
- Nothing is announced; attackers see it stand, then leave. At the end: `delete_client`, with HH-0505's park and HH-0514's group save.

**3. Immunity: one predicate, `player_session::is_untouchable(client)`** (a body, or any player while the server disconnects everyone, section 4).
- **HP has one door** (measured by grep: no server code writes a player's `m_hp` outside `action/health.cpp`). `health::apply_delta` with a loss to an untouchable player changes nothing and emits neither `on_hit` nor `on_damaged`. That covers melee, spells, areas, fields, poison, spikes, meteors, curses, life drain and NPCs, whatever calls it. `client_killed_handler` returns at once (some callers kill without asking for HP).
- **Effects have no door:** 33 direct writes of a player's `m_magic_effect_status` and 3 of `m_is_poisoned` (counted in the grep). They go through one new `status_effect::inflict(...)`, which refuses the untouchable and says so, so no flag, notice or delay event follows. A grep in the review proves none is left.
- **The rest** (armour wear, SP and MP drains, knockback, the attacker's gains): the `m_is_gm_mode` target tests at combat_manager.cpp 447, 908, 2536 and the ten in magic_manager.cpp become the predicate; SP drain (1311) gains it beside its `slate_invincible` test.

**4. Forced paths, and how the server tells them apart**

| Path | What the server sees | Result |
|---|---|---|
| Shutdown, restart | its own `m_on_exit_process` | all immobile and immune from that moment (batches of 15 leave) |
| GM disconnect, kick | its own call | gone at once, no lock. (`force_disconnect_account` with its 5 s client countdown has no caller; if used: immobile and immune, and the server ends it itself) |
| Server fault, failed init, `check_character_data` | its own call | gone at once |
| Kick caused by the player; full send queue (he stops reading) | its own call, the list in "Today" | a body |
| Lost line (cable, wifi, power) | **nothing**: silence, then the 30 s timeout, or a send that times out | a body; **until then he is an ordinary, mortal target** |
| Client killed or crashed, window closed, voluntary end | the peer's FIN or RST: `SocketClosed` (asio_socket.cpp) | a body if damaged under 10 s ago |

Killed, crashed and closed cannot be told apart. A line's silence *can* be told from a close; a router that sends RST for a dead line looks like a close.

**5. Effects at a forced logout.** Ended there; *that character's* login is refused for what remained, counted from the disconnect: the longest of hold 30 s, paralysis 50 s, weapon paralysis 10 s (the trigger time of its MagicRelease event, read before the events are removed) and poison. Poison has no end: every 12 s it may end, with (skill 23 - 10 + resistance)%, at least 10%. It is rolled at the disconnect with the same rolls, **at most 60 s** (uncapped at 10%: mean 120 s, one in 20 over 336 s, derived). No lock for the dead, a GM disconnect, a shutdown, a server fault.
- *Stored:* a map in `CGame`, character -> end on the steady clock; pruned on the tick and by character deletion. It survives the freed slot and the park. A restart drops it: no player causes one and it takes about as long; otherwise a column and a schema release.
- *Told:* at login, "Your character is still held, paralysed or poisoned. Try again in N seconds." A new `PacketLogEnterRefused` in the protocol 7 step.

**6. Coming back.** After the password, in `request_enter_game` and again in `request_init_player_handler`, **the lock is checked first**, before the AccountInUse prompt and before the old session is touched: a connected session that carries an effect refuses a forced login too, and stays as it is. Without a lock the same character takes his body over at once, without the prompt, by the existing save-and-delete: nobody can hurt a body, so a gap without one gives nothing away. **Another character** waits: the enter-game answer is held until the body has left (excepted from `login_first_message_timeout`); a forced login that closes a connected fighter makes a body first. Takeover copies `m_last_damage_taken_time` (recall lock).

## What the quote opens

**Closing or killing the client in a fight saves the character every time.** At 1 HP: immune at once, gone after 10 s, back at the same spot with that HP when he likes. Attackers lose the kill, the drops and the PK. A one-key process kill is as good as invulnerability, for players and against monsters. The lost line, which the rule protects, gains less: it is mortal through the up to 30 s of silence first.

## Where it hits honest play (d-100)

Poisoned and disconnected: up to 60 s out of the game. Held and disconnected in an undamaged moment: gone at once, with only the lock. Summons are lost. Nothing else is refused or slowed.

## Question (the user's)

**Who gets the immunity?**
- **A. As quoted, everyone** whose session is forced to end. Simple; the abuse above is open.
- **B (pick). Only who did not end it himself:** the server's own disconnects, and a line that went silent. When the *client* closed the connection (FIN or RST), or caused a kick, the body still cannot move and still stands the 10 s, **but can be hit**. The quote keeps "being forced": the server or the line forces, a closed client does not. Nothing is gained by faking silence, since a silent line is mortal for its 30 s first. Price: a client crash and a router's RST are honest and look like a close; such a player risks 10 s, against at once today.
- **C. Everyone, but once in 10 min per character;** further ones can be hit. Keeps the crash safe, gives every player one free escape per fight.

B and C bring back for mortal bodies: death while a body (usual kill and drops, leaves on the next tick, no lock); effects that land count for the lock at leaving; and a takeover in one handler at RequestInitData (names in separate pending fields until the load, so that an unloaded character is never saved, HH-0176), because an attacker's target must not vanish between two login steps. A fixed 10 s either way: a hit does not extend it.

Smaller, taken as stated unless the user says otherwise: the 60 s poison cap, locks dropped by a restart, X and Alt+F4 as a voluntary logout's countdown that effects do *not* refuse (a window must be closable; the lock follows).

## Files

Server: `player_session.*`, `client.*`, `game.*`, `game_timer.cpp`, new `logout_locks.*` and `status_effect` inflict (in `status_effect_manager.*`), `action/health.cpp`, `combat_manager.*`, `magic_manager.cpp`, `entity_manager.cpp`, `dynamic_object_manager.cpp`, `item_manager.cpp`, `delay_event_manager.*`, `teleport_handler.cpp`, `login_server.*`, `wmain.cpp`, `connection_monitor.cpp`, `packet_guard.cpp`, `msg_dispatch.cpp`, `action/action_pipeline.cpp`; with B or C also `player_persistence.*`, `init_data.cpp`. Shared owner: `asio_socket.*`, login reply packet. Client: countdown, effect handlers, login reply, `lan_eng.h`. After HH-0505 A/B and HH-0451, with protocol 7. Reviewed (Opus).

## Tests

1. Countdown: move, hit, 0-damage hit, hit and heal, each effect before and during; X and Alt+F4.
2. Every row of section 4, damage 1, 9 and 11 s old; a frozen client; a router RST.
3. A body against every damage cause, effect, drain, knockback, teleport, NPC, summon and kill path: HP, MP, SP, wear, effects and place unchanged, nothing credited.
4. Locks: each effect, poison rolls, dead, forced login against a held session, other character, deletion, park.
5. With B or C: killed body, effect on a body, one-handler takeover. 200 bodies then 200 logins (slot reuse). Windows and Linux.
