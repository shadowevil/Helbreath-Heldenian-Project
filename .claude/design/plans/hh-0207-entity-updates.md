# HH-0207 plan: one batched entity-update message for every NPC and player

Status: plan, 2026-11-27 (researcher, read-only). Ticket HH-0207, relates to HH-0134 (`hh-0134-protocol.md`). SDL lines are
from the newer copy `Helbreath-SDL/Helbreath/src/` (protocol.h dated 2026-11-09; the Helbreath-Demo copy is older). Our lines
were read from the working tree on 2026-11-27 while HH-0134 C6 is mid-edit: **find each site by function name**.

Rulings served: the user, 2026-11-27, adopt the SDL protocol for NPC/player updates (very minimal information, an enum for
creature vs player, batched); and, same day via the Coordinator, "every NPC/player goes through a single network call".
d-040 (3.82 feel) and d-049 (no parallel paths) bind the cutover.

## 1. What SDL actually does (verified unless marked)

**SDL does not use one message for every entity update.** It has one batched message for motion only (step, stop, turn), and
separate messages for the rest. Its kind enum rides only the appear message. Section 4 follows the user rule and goes further
than SDL: one message id, one enqueue path, a kind enum on every entry.

| Event | SDL message | Layout | Where |
|---|---|---|---|
| enters interest | `entity_appeared` 0x0083 | `entity_kind` u8 (player 0, creature 1, pet 2), u32 object_id, i16 x, y, u8 dir, appearance, display_id, creature_id, attack_delay_ms, name, faction, engagement, protection, criminal_count, dead, worn, subtitles, summon and gm fields (large, variable) | `shared/net/protocol.h:3043-3144` |
| then | `entity_status_effects` (if any), `entity_status_changed` (players) | separate messages | `server/world_runtime_streaming.cpp:125-151` |
| leaves / removed | `entity_vanished` 0x0085 | u32 object_id, u8 reason (5 B) | `protocol.h:3242-3251`; `world_runtime_streaming.cpp:157-163` |
| step / stop / turn | `entity_motion_bundle` 0x0200 | u16 id, u8 count 1..128, entries: u8 op (bits 0-1 step/stop/turn, bit 2 running, bits 3-5 dir, bits 6-7 zero), u32 object_id; a step adds i16 x, y (destination). Step 9 B, stop/turn 5 B | `protocol.h:188-199, 3264-3307` |
| melee result | `swing_resolutions` 0x021E, bundled the same way | 15 B entries, cap 96 | `protocol.h:3482-3517` |
| attack, hp, gear, status | `attack_event`, `entity_hp`, `entity_equipment_updated`, `entity_status_changed`, ... | one message each | `protocol.h:64-65, 77, 93` |

Batching and flush (verified):
- The batch lives in the per-client `connection`: `append_batch_entry(batch_id, entry, max_entries)` opens or extends the one open
  batch; a batch of another id, or a full one, is closed first (`shared/net/connection.h:71-77`, `connection.cpp:31-64`).
- **Ordering contract:** `queue_message` closes the open batch into the stream first, so the stream order is the order the
  server produced (`connection.h:63-65`, `protocol.h:196-198`). Only `move_confirm`, `move_reject` and `server_time_response`
  may overtake (`queue_overtaking`, `connection.h:67-69`): they name no other entity.
- `flush()` closes the batch and sends the whole outbound buffer in one send (`connection.cpp:138-141`). It runs per client in
  `service_clients` **every loop pass** (`world_runtime.cpp:996`, `world_runtime_sessions.cpp:713`), after that client requests
  are dispatched. The simulation runs on a fixed 50 ms tick (`world_runtime.h:497`, `world_runtime.cpp:840`): creature motion
  bundles per 50 ms tick, a player step leaves in the pass that handled it (HB-0399, user: player movement stays immediate;
  measured 1.5-4.2 ms to the observer). Cap 128 motion entries (one 1460 B segment); count byte max 255 (`connection.h:151-152`).
- Sequencing: stream order only, no sequence numbers on entity messages. A stop is settled 150 ms after the last step
  (`world_runtime.h:680`, `world_runtime_streaming.cpp:343-359`) so walking does not flicker.
- **Interest management:** a per-observer `known_ids` list, Chebyshev radius 20 on the same map (`world_runtime.h:611`,
  `world_runtime_streaming.cpp:21-29`). `stream_to` sends `entity_appeared` once on entry and `entity_vanished` on exit; motion goes
  only to observers that know the subject (`world_runtime_streaming.cpp:31-165, 280-290`). One function streams players and
  creatures, keyed by `entity_kind`.
- Measured (ticket HB-0399, 50 walking bots): messages/s 108 -> 50.3, sends/s 72.8 -> 44.8, wire B/s 1568 -> 1222, step RTT
  p99 168 -> 69 ms. Bots are players, which were not held for the tick; a creature crowd gains more (SDL estimate, unmeasured).

## 2. Ours today (verified unless marked)

- **One funnel already exists**: `CGame::send_event_to_near_client_type_a(owner_h, owner_type, msg_id, msg_type, v1, v2, v3)`
  (server `game.cpp:3332-3743`), a player half and an NPC half. About 80 call sites (grep: 52 NullAction, 20 Damage, 5 Dying,
  5 + 5 EventLog Confirm/Reject); the pipeline reaches it through `broadcast_motion` (`action/broadcast.cpp:65-69`) for player
  actions and NPC move, attack and knockback (`action/action_pipeline.cpp:534-574`).
- It writes **one framed, encrypted message per viewer per event**: `send_msg` -> `send_msg_async` -> one heap frame
  `[key:1][size:2][payload]` and one `async_write` each (`shared/net/asio_socket.cpp:566-573, 595-623, 629-656`), `no_delay` on
  (`asio_socket.cpp:182`), so roughly one TCP segment per message. Write queue cap 5000 frames (`asio_socket.h:286`).
- Interest is **geometric, with no per-client state**: viewers on the map within RangeX 12 / RangeY 8, plus RangeBuffer 3 for
  EventLog, moves and Dying (`game.cpp:3340-3343, 3419-3429`), a 31 x 23 rectangle for those. "Near" viewers (x +-11, y +-9,
  `game.cpp:3463-3466`) get a short packet with `object_id + NearbyOffset` (30000); the outer ring gets the full packet so it can
  create the entity.
- Payload sizes (derived from the packed structs, `packet/packet_event.h:57-128`; PacketHeader 6, PlayerAppearance 52,
  PlayerStatus 28, EntityStatus 13): `PacketEventMotionPlayer` 108 B, `PacketEventMotionNpc` 36, `Move` 18, `Short` 14, `Attack`
  13, `DirOnly` 9. **NPC Move, Run and stop send the full 36 B packet to near viewers too** (`game.cpp:3656-3684`).
- Owner rules (`game.cpp:3351-3361`): the owner itself receives NullAction, Damage, Dying and Confirm. The HH-0134 glide relies
  on the NullAction-to-owner after a blocked move (`hh-0134-protocol.md` section 5).
- Per-viewer fields: player status relationship, side-filtered poisoned/illusion, admin invisibility (`game.cpp:3431-3457`); NPC
  relationship (`game.cpp:3643`). Entries with a body are built per viewer.
- Other entity senders: the `request_full_object_data` reply builds an EventMotion stop directly (`game.cpp:9420-9501`); map
  data (`compose_move_map_data`, `game.cpp:3745`) ships the owners of newly revealed tiles inside MoveConfirm, init and panning.
- Client: `screen_on_game_network.cpp:42-48` dispatches EventMotion -> `CGame::motion_event_handler` (`game.cpp:6177-6374`) and
  EventLog -> `log_event_handler` (`game.cpp:2103-2162`). Both feed `CMapData::set_owner` (`map_data.cpp:410`), the tile-grid
  store that carries slides (HH-0141). An offset id with an absolute tile inside the window is placed absolutely
  (`map_data.cpp:430-438`); a short update that lands on another owner asks `request_full_object_data` (`map_data.cpp:688` and
  four more). The handlers get no `msg_size`, and `PacketCast` checks nothing.
- Server loop: `game_process` (npc_process, then msg_process) every 20 ms (`wmain.cpp:297-306`; `300 / GameTickMultiplier`
  with the multiplier 15, `global_def.h:5`). Player requests and NPC actions are produced in the same pass, so a flush once per
  pass gives players the same latency as today (no SDL-style player exception needed).

## 3. Traffic per client with a full screen (DERIVED, not measured: no traffic counter exists in server, client or socket)

NPC cadence (derived from code): an idle-walking NPC acts every `m_action_time` plus a spawn jitter of `rand() % (300 * 15)`
= 0-4500 ms (`entity_manager.cpp:293`); config median 800 ms (115 rows in `npc_configs.data.sql`, range 400-60000), so about
3 s, **0.33 events/s**. Attacking NPCs re-roll a reduced interval every tick with a 1500 ms floor (`entity_manager.cpp:1116-1135`),
so about **0.67 swings/s plus the target Damage event**. Assumed, not checked: one broadcast per NPC action (a wandering step
moves one tile). Per message on the wire: payload + 3 frame + about 40 TCP/IP.

| Scenario (in the 31 x 23 rect) | Today msgs/s | Today B/s (payload / wire) | After msgs/s | After B/s (wire) |
|---|---|---|---|---|
| A: 100 wandering NPCs | 33 | 1.3 K / 2.6 K | about 24 (Poisson, 0.66 entries per 20 ms tick) | about 1.8 K (-30%) |
| B: 300 NPCs, 90 fighting 10 players, players moving | about 215 | 7.1 K / 15.7 K | about 49 (one per tick) | about 5.1 K (-67%) |

After assumes entries of 8 B near and 31 B with a creature body in the ring (39% of the rect area), one frame per tick with
entries, and no other message closing the batch. The frame count is bounded by the 20 ms tick: **light crowds gain mostly in
bytes, dense crowds in messages and segments**. Every other message to the client (Notify, chat) closes the open batch, so the
real figure sits between these and today; cycle E1 measures it. Aside (unverified against 3.82): the jitter is scaled by
`GameTickMultiplier`; the 3.82 source likely used `rand() % 300`. NPCs may wander up to 4.5 s slower than 3.82. Separate ticket.

## 4. Wire format: `EntityUpdates` (new MsgId), the only entity message

All little-endian, packed, new header `packet/packet_entity.h`. Field names follow the existing packet files (see the HH-0134 note).

Frame: `PacketHeader { u32 msg_id = EntityUpdates; u16 msg_type = entry count, 1 or more }`, then the entries back to back.
Cap: `entity_updates_max_bytes` = 1400 B payload (one 1460 B segment with the 3 B frame); a full batch closes and a new one opens.

Entry head, 4 B:
```
u8  op         entity_op
u8  meta       bits 0-3 dir (0 none, 1..8 as in `game/direction_helpers.h:10-20`), bits 4-5 kind (entity_kind), bit 6 has_body, bit 7 zero
u16 object_id  the real id: players 1..MaxClients-1, NPCs NpcMin + handle; no NearbyOffset on the wire
```
Kind enum, shared `entity/entity_kind.h`: `namespace entity_kind { enum type : uint8_t { player = 0, creature = 1 }; }`
(2 bits leave room for two more; direction is 1..8, so it needs 4 bits). The server maps `owner_class::Player` / `Npc`; the client checks it against the id range and
refuses a mismatch.

Ops, `namespace entity_op { enum type : uint8_t { ... } }`, payload after the head:

| op | value | replaces (msg_type) | payload | entry B |
|---|---|---|---|---|
| stop | 0 | Type::stop | i16 x, y | 8 |
| move | 1 | Type::Move | i16 x, y (destination) | 8 |
| run | 2 | Type::Run | i16 x, y | 8 |
| attack | 3 | Type::Attack | i8 target_dx, i8 target_dy, i16 attack_type | 8 |
| magic | 4 | Type::Magic | i16 magic_type (no fixed 10) | 6 |
| get_item | 5 | Type::GetItem | none | 4 |
| damage | 6 | Type::Damage | i32 damage, u8 attacker_weapon, u8 flags (`damage_flag`, HH-0134 C1) | 10 |
| damage_move | 7 | Type::DamageMove | i16 x, y, i32 damage, u8 attacker_weapon, u8 flags | 14 |
| attack_move | 8 | Type::AttackMove | i16 x, y, i8 target_dx, i8 target_dy, i16 attack_type | 12 |
| dying | 9 | Type::Dying | i16 x, y, i32 damage, u8 attacker_weapon, u8 flags | 14 |
| state | 10 | Type::NullAction | i16 x, y; has_body always set | 8 + body |
| appear | 11 | EventLog Confirm | i16 x, y; has_body always set | 8 + body |
| leave | 12 | EventLog Reject | none | 4 |

Body, only when has_body (built per viewer):
- player, 93 B: `i16 type; char name[10]; PlayerAppearance appearance (52); PlayerStatus status (28); u8 dead`
- creature, 23 B: `i16 config_id; char name[5]; EntityAppearance appearance (2); EntityStatus status (13); u8 dead`

**When the body rides** (3.82 geometry kept, section 5): op `state` and `appear` always; any other op for a viewer in the outer
ring, **except** attack, attack_move, magic, damage, damage_move and dying (short in the ring today too). **Change:** NPC move,
run and stop to near viewers drop the body (36 B today, 8 B now); the absolute x, y heals what the body used to. Positions
become absolute for players too (near moves were DirOnly): fewer desyncs, same slide code.

Decoder (shared, used by the client; refusals logged once per session): refuse count 0, dir 9-15, an entry past the frame, trailing bytes,
an unknown op, kind 2 or 3, reserved bits set, a kind that does not match the id range, and `state` or `appear` without a body.
The client dispatcher passes `msg_size` to this handler (the old handlers never got it).

Retired in the wire cycle (d-049, no dual path): `MsgId::EventMotion`, `MsgId::EventLog`, `PacketEventLogBase/Player/Npc`,
`PacketEventMotionPlayer/BaseId/Npc/Move/Short/Magic/Attack/DirOnly`, `NearbyOffset` on the wire (the client may keep it inside
`set_owner`), and the `Sentinel` damage values on the wire (they become `flags`). Untouched: `EventCommon`, `NearTypeB`, dynamic
objects, ground items, chat, Notify, map data, motion replies.

## 5. Batching and interest design

- **Batch at the per-client choke point**, as SDL does. Verified: `send_msg` is the only public send used outside the class
  (`asio_socket.h:190-195`; `send_msg_async` and `send_msg_blocking_mode` have no callers in `server/` or `client/` by grep;
  `send` is private), and the server has no `std::thread` of its own (grep), so all sends, Notify and MoveConfirm map data
  included (they call `m_socket->send_msg`), pass the choke point on the game thread. `ASIOSocket` (shared) gains `append_batch_entry(uint32_t batch_msg_id,
  std::span<const uint8_t> entry, std::size_t max_bytes)` and `close_batch()`. **Every `send_msg` closes the open batch first**,
  so no other message overtakes or falls behind an entry (Damage vs its HP Notify, Dying vs leave, MoveConfirm map data vs moves).
  No overtaking exception: our MoveConfirm carries entities in its map data. A batch is one key, one encryption, one async frame.
  Game thread only (all senders are).
- **Flush once per main-loop pass**: `CGame::flush_entity_batches()` at the end of each `wmain.cpp` loop iteration, over a dirty
  list of handles that opened a batch (no scan of 2000 clients). Entries from `game_process` leave right after the 20 ms tick
  that made them, in the same pass as the MoveConfirm today. No longer hold is proposed: it would hold every other message too
  (ordering), against d-040.
- `delete_client` drops the socket and its batch together; the blocking shutdown path closes the batch through `send_msg`.
- **One server path** (the user rule): new `server/entity_stream.{h,cpp}`. `entity_stream::publish(game, entity_ref subject,
  const entity_event& ev)` selects the viewers (current geometry and owner rules, one loop for both kinds), builds head and payload
  once and the body per viewer when needed, and appends through one function, `append_entry(viewer_h, bytes)`.
  `send_event_to_near_client_type_a` becomes a thin adapter from (msg_id, msg_type, v1..v3) to `entity_event`, so the 80 call
  sites stay as they are (their signature change stays out of scope, as in HH-0134). The full-object reply calls
  `entity_stream::send_to(viewer_h, subject, entity_op::stop, with_body)`.
- **Interest: keep the 3.82 geometry, no known-set, in HH-0207.** The client also learns entities from map data (MoveConfirm
  strips, init, panning) and drops them silently when its window pans, so a server `known_ids` list would have to mirror the
  client map window exactly or desync. The geometric rule is what 3.82 does (d-040), and the near rule already lets most entries
  go without a body. Cost: an entity in the outer ring still carries its body on each step (about 39% of the rect area). A
  known-set (SDL `known_ids`) is the follow-up if the E1 and E7 numbers show ring bodies dominate.
  **Coordinator flag:** map data stays outside the stream; ask the user whether it should fold in later.
- **One client path**: `CGame::entity_updates_handler(data, size)` decodes and, per entry, fills the `entity_event` from cycle E4
  and calls `apply_entity_event`. The `set_owner` mapping: a body entry passes the real id and x, y; `leave` passes the real id
  with x, y = -1 (the removal path, `map_data.cpp:439-441`, as `log_event_handler` Reject does today); every other no-body entry
  passes id + NearbyOffset and its x, y, or -1, -1 for attack, magic, get_item and damage. `set_owner` places an offset id
  absolutely only for Move, Run, DamageMove, Damage and Dying (`map_data.cpp:430-433`), so **E5 adds stop and AttackMove to
  that list**, or their x, y would be ignored. `apply_entity_event` keeps every current side effect: the own-player NullAction sync and its Move/Run guard
  (`game.cpp:6296-6321`), floating texts, the halo on appear (`game.cpp:2145-2153`) and `remove_by_object_id`. Entries apply in
  order. New: an entry without a body for an id that `set_owner` cannot place calls `request_full_object_data` (the server already
  dedupes it, `game.cpp:9433-9437`).

## 6. Changes per file

Shared: `packet/packet_entity.h` (new: enums, head, payloads, bodies, caps, `encode_entry` / `decode_entity_updates`);
`entity/entity_kind.h` (new); `net/net_messages.h` (add `EntityUpdates`, remove `EventMotion`, `EventLog`); `packet/packet_event.h`
(delete the motion and log structs); `net/asio_socket.{h,cpp}` (batch API, close on `send_msg`; Debug traffic tally);
`version.h` (`protocol_version`, section 7); `entity/action_id.h` (`Sentinel` leaves the wire; keep server-side or move).

Server: `game.cpp` (`send_event_to_near_client_type_a` -> adapter, full-object reply, `flush_entity_batches`, a Debug `traffic`
console line); `game.h`; `entity_stream.{h,cpp}` (new); `wmain.cpp` (flush call at the end of the loop pass); build lists
`Server.vcxproj`, `.filters`, `CMakeLists.txt`. Call sites in `combat_manager.cpp`, `entity_manager.cpp`, `delay_event_manager.cpp`,
`dynamic_object_manager.cpp`, `action/*.cpp`: unchanged.

Client: `map_data.cpp` (stop and AttackMove join the absolute-position list, `map_data.cpp:430-433`); `game.cpp` (delete `motion_event_handler` and `log_event_handler` after E4 moved their bodies into `apply_entity_event`;
add `entity_updates_handler`); `game.h`; `screen_on_game_network.cpp` (dispatch `EntityUpdates` with `msg_size`; drop the two old
cases); `floating_text_manager.cpp` (read `flags`, if HH-0134 C8 has not); `agent_bridge.{h,cpp}` (Debug journal: per frame
`entity_updates` count and bytes, decode refusals); build lists if a new file is added.

## 7. Commit cycles (Mode 1 each; the wire cycle is three passes, one commit, as HH-0134 C6)

Prerequisite: HH-0134 C6 and C7 committed (same files: server `game.cpp`, client `game.cpp`, `packet_motion.h`). HH-0134 C8 reduced
as in section 8.

| # | Area | Wire | Content | Files (est.) | Test |
|---|---|---|---|---|---|
| E1 | shared + server | same | Debug traffic tally in `ASIOSocket` (per msg_id messages and bytes, frames, writes), modelled on SDL `traffic_tally` (`connection.h:36-53`); server console `traffic <char>` prints per-second rates over the last 10 s | 4 (asio_socket h/cpp, server_command or game.cpp, game.h) | **M1 baseline** |
| E2 | shared | same | `do_async_write` writes every queued frame in one `async_write` (buffer sequence, cap 64 KB): one segment per pass instead of per message, for all messages | 2 | M1 again (segments), smoke |
| E3 | server | same | extract `entity_stream` from `send_event_to_near_client_type_a` (viewer selection, per-viewer build, one send point); the full-object reply uses it; old packets unchanged | 5 (game.cpp/h, entity_stream h/cpp, build lists x3) | smoke walk, fight, spawn |
| E4 | client | same | `motion_event_handler` and `log_event_handler` parse into one `entity_event`; one `apply_entity_event` holds all side effects | 2 (game.cpp/h) | smoke, T9 feel |
| E5 | **all** | **v4** | shared pass: `packet_entity.h`, `entity_kind.h`, MsgId, batch API, delete old structs and ids, `protocol_version` 4. Server pass: `entity_stream` emits entries into the batch, flush in `wmain.cpp`. Client pass: decoder + `entity_updates_handler`, dispatch, `map_data.cpp` list, the no-body unknown-id fallback to `request_full_object_data` (it replaces the body E5 removes), old handlers gone | shared 6, server 4, client 5 | T1-T8 |
| E6 | client | same | Debug journal records (entity_updates count, bytes, refusals, fallbacks) | 2 | T6, T7 |
| E7 | none | same | **M2 measurement**, before/after table into the ticket; CHANGELOG | 0 | M2 |

Protocol bump: **in E5 only**, 3 -> 4 (C6 moves to 3 and its builds already reach the deployed server and test clients). Keep 3
only if the Coordinator confirms no protocol-3 build left DEV before E5. E2 is optional: drop it if M1 shows the kernel already
coalesces; it is the one cycle that touches the client and login sockets too. E1 counters stay Debug only
(`DEF_CLAUDE_TESTING` or `_DEBUG`, as the journal does).

## 8. HH-0134 C8: recommendation

**HH-0207 supersedes the event half of C8; C8 keeps only the request half.** C8 would type `PacketEventMotionAttack/Damage/
Magic/Dying` and E5 deletes those structs, so doing both writes code to delete it (d-049 spirit, as HH-0134 already rejected
temporary duplicates). E5 carries the C8 field choices as entry payloads (target_dx/dy, attack_type, damage + attacker_weapon +
`damage_flag`, raw `magic_type` without the 10, and the `broadcast.cpp` `magic_payload` change). C8 shrinks to
`PacketCommandCastMagic` and the `client_common_handler` Magic case (client to server, not an entity update), which can ride
C6 or stand alone. C9 deletes only what C6 retired; the event struct and `Sentinel` cleanup moves into E5.

## 9. Test plan (d-051: the Coordinator deploys and runs the one server; agents run muted scratch clients, bridge 8891-8898)

Crowd setup (needs the Coordinator): a Developer-level test character; `/spawn <npc_id> 50` (cap 50 per call,
`game_cmd_spawn.cpp:27-28`) four to six times with wandering neutrals (Rabbit 1, Cat 2) for scenario A, then hostile slimes plus
2-4 fighting clients for B. Record map, tile and NPC count with each measurement.
- **M1 / M2:** server `traffic <char>` over 10 s for an observer client standing still, then walking; per message id and total:
  messages/s, payload B/s, frames/s, writes/s. Same crowd before (E1) and after (E5). Done-when numbers go into the ticket.
- **T1 login gate:** a protocol-3 client is refused; a fresh one logs in.
- **T2 crowd render:** 200+ NPCs visible; screenshots match the M1 run; no entity missing or doubled after walking 30 tiles out
  and back (ring entries and map data together).
- **T3 order:** client A attacks an NPC to death next to B: B sees swing, damage numbers, dying and the corpse in order; the
  order of entity entries and Notify messages in the journal matches the E1 baseline run (todays order is not otherwise verified).
- **T4 players:** A walks and runs past B: smooth slide (HH-0141 frame_trace vs the E4 baseline), absolute tiles match the server.
- **T5 state:** equip and unequip, combat stance, invisibility and a status spell: `state` entries update B.
- **T6 desync heal:** a forced unknown id (journal) triggers one `request_full_object_data` and the entity appears.
- **T7 malformed:** a Debug bridge inject of a truncated and a trailing-byte frame is refused and logged, the session survives.
- **T8 own player:** blocked move still gets the NullAction-to-owner and the HH-0134 glide (T3 of that plan) passes.
- **T9 feel (d-040):** NPC wander cadence and combat timing look as before; walk feel unchanged.

## 10. Risks

- Same files as HH-0134 C6/C7 and other tickets (server and client `game.cpp`, `game.h`): sequence after they commit.
- A layout mismatch fails silently in old code; the new decoder checks lengths, and the bump makes a stale client fail at login.
  Rebuild and redeploy both sides together.
- Every non-entity message closes the batch: if Notify or chat interleave heavily, frames shrink toward one per event. M2 shows it;
  the remedy (moving more per-event Notify into entries) is a follow-up, not in scope.
- Absolute positions for near moves change one behaviour: a client that disagreed with the server about an entity tile now
  jumps to the server tile (today it drifts). Expected to look better; watch T4.
- Dropping the NPC near body removes the 3.82 resync-on-every-step; an NPC the client never learned stays invisible until the
  fallback asks for it (in E5, so there is no gap).
- `ASIOSocket` is shared with the client and login sockets: the batch API is inert unless called; E2 changes every write.
- Per-viewer bodies keep the per-viewer build cost; the `m_client_shortcut` scan per event is unchanged (CPU, not bandwidth).
- `.claude` is 1.2 GB (S1 flag, scratch 1.23 GB): unrelated, for the Coordinator to prune.

## 11. Out of scope

- A per-client known-set (SDL `known_ids`) and folding map data entities into the stream (Coordinator / user call, section 5).
- The `send_event_to_near_client_type_a` call-site signature (80 sites) and typed call sites.
- `EventCommon`, `NearTypeB`, effects, items, dynamic objects, chat, Notify; appearance format redesign (the 52 B
  PlayerAppearance with 16 item/display ids is sent whole in bodies).
- Server-side spatial index for viewer selection.
- The NPC jitter scaled by `GameTickMultiplier` (`entity_manager.cpp:293`) and the unsigned underflow in the attack interval
  re-roll (`entity_manager.cpp:1119-1126`, `uint32_t` minus up to 8250): separate tickets, verify against 3.82 first.
