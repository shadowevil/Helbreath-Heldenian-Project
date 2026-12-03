# HH-0134 plan: protocol - move sequence ids, typed reject reasons, typed event payloads

Status: plan, 2026-11-27 (researcher, read-only). Part of HH-0130 (`action-system-overhaul.md`, P3). User approved a
`protocol_version` bump ("Go", 2026-11-27). Lines were re-grepped on 2026-11-27 from the working tree. Both `game.cpp` files
were being edited by other tickets during the survey, so **find each site by function name**; the line is secondary.

## 1. Messages on the motion path today (verified unless marked)

| Message | Struct (shared) | Sent at | Read at |
|---|---|---|---|
| `CommandMotion` request | `PacketCommandMotionBase` / `Simple` / `Attack`, `packet/packet_request.h:161-180` | client `game.cpp` 8 sites: `command_processor` 5168, right-click turn 5546, `process_motion_commands` 5650 / 5697 / 5751 / 5789 / 5821 / 5838; builders `packet_send_helpers.h:37,55` | server `CGame::client_motion_handler` `game.cpp:1144` -> `action::handle_motion` `action/action_pipeline.cpp:388` |
| `MoveConfirm` (1001) | `PacketResponseMotionMoveConfirm` `packet/packet_motion.h:12` + map data | `client_motion_move_handler` `game.cpp:1311` | `CGame::motion_response_handler` client `game.cpp:4825` |
| `MoveReject` (1010) | `PacketResponseMotionMoveReject` `packet_motion.h:23` (full appearance) | `game.cpp:1350`, then a NullAction broadcast at 1380 | client `game.cpp:4865` |
| `MotionConfirm` (1020) | `PacketResponseMotionHeader` `packet/packet_response.h:44` (header only) | stop `game.cpp:6688`, get_item `item_manager.cpp:500`, magic `magic_manager.cpp:173` | client `game.cpp:4798` |
| `MotionAttackConfirm` (1030) | same header-only struct | `client_motion_attack_handler` `game.cpp:5538` (skipped for AttackMove: `response=false`) | client `game.cpp:4799` |
| `MotionReject` (1040) | `PacketResponseMotionReject` `packet_motion.h:37` (x, y) | `send_object_motion_reject_msg` `game.cpp:9571`, from `refuse()` `action_pipeline.cpp:250` and on result 2 `action_pipeline.cpp:457` | client `game.cpp:4803` |
| `EventMotion` | `PacketEventMotion{Player,Npc,Short,Move,Attack,DirOnly}` `packet/packet_event.h:57-128` | `CGame::send_event_to_near_client_type_a` `game.cpp:3353` (player half 3366, NPC half 3589); 80 call sites, 53 NullAction, 20 Damage, 5 Dying (grep count) | `CGame::motion_event_handler` client `game.cpp:6088` |
| `CommandCommon` / `CommonType::Magic` (cast at target) | `PacketCommandCommonWithTime` `packet_request.h:112` | `CGame::point_command_handler` client `game.cpp:4647` (target id in `time_ms`, 4669) | `client_common_handler` server `game.cpp:5871`, case at 6101 |

Replies are one per request: AttackMove gets MoveConfirm only (the swing runs with `response=false`). **No reply** when: the
route is unknown (`action_pipeline.cpp:399`), a handler returns 0 (bad dir, off-map), or the early returns in
`client_motion_handler` (killed, not initialised). The client still counted those sends (`note_sent`), so a dropped request
holds an in-flight slot until the next reject clears all (`action_controller.cpp:168`).

## 2. Overloads found

| Where | Overload | Now / later |
|---|---|---|
| `CommandMotion` Magic | spell id travels in `dx` (client `game.cpp:5838`), echoed as EventMotion `v1` (`broadcast.cpp:29`) | **now** |
| `CommonType::Magic` | target object id in `time_ms`; spell id in `v3` +100 (server subtracts 100, `game.cpp:6108`) | **now** (G3 S2) |
| EventMotion Magic | `PacketEventMotionShort`: v1 = spell id, v2 = fixed 10 cut to uint8 | **now** |
| EventMotion Damage / DamageMove | `Short`: v1 = damage or `Sentinel::DamageImmune` / `MagicFailed` (`entity/action_id.h:25`), v2 = attacker weapon (or -1 = 255) | **now** (wire); call sites later |
| EventMotion Dying | `PacketEventMotionMove`: v1 damage, v2 weapon, plus x, y | **now** |
| EventMotion Attack / AttackMove | v1/v2 target delta (int8), v3 attack type | **now** (rename fields only, same layout) |
| `send_event_to_near_client_type_a(..., v1, v2, v3)` signature | 80 call sites in 14 `.cpp` files | **later** (own ticket, mechanical) |
| `PacketEventCommon*`, `NearTypeB` v1..v4 | effects, items | out of scope |

`PacketEventMotionMagic` (`packet_event.h:107`) is defined but unused today: it is free to redefine.

## 3. New and changed structs (field by field)

Field names follow the existing packet files (lower snake_case, no `m_`). The project rule says wire structs are Hungarian;
these files are not. Match the files; Coordinator to confirm.

Shared vocabulary, `game/action/action_result.h` (extend; keep `action_result` as the server-side log reason):
```
namespace motion_reject { enum type : uint8_t {
  unspecified = 0, blocked_entity = 1, blocked_terrain = 2, bad_origin = 3, too_fast = 4,
  held = 5, knockback_invalid = 6, invalid = 7 }; }
namespace damage_flag { enum type : uint8_t { none = 0, immune = 1, magic_failed = 2 }; }
```
`too_early`, `client_clock_fast`, `batch_too_fast` all map to `too_fast` on the wire (the log keeps the detail);
`no_knockback_pending` / `knockback_wrong_dir` -> `knockback_invalid`; handler result 2 -> `bad_origin`. Sequence ids need no ordering helper: the client matches by membership in its in-flight ring (section 5).

Requests (`packet_request.h`):
- `PacketCommandMotionBase { PacketHeader header; uint16_t seq; int16_t x; int16_t y; uint8_t dir; uint32_t time_ms; }` -
  msg_type = action. `dx`, `dy`, `type` leave the base. `PacketCommandMotionSimple` becomes `PacketCommandMotion : packet_base { base; }`
  for stop, Move, Run, DamageMove, GetItem.
- `PacketCommandMotionAttack : packet_base { base; int16_t target_x; int16_t target_y; int16_t attack_type; uint16_t target_id; }`
- `PacketCommandMotionMagic : packet_base { base; int16_t magic_type; }` (new)
- `PacketCommandCastMagic : packet_base { PacketCommandCommonBase base; int16_t target_x; int16_t target_y; int16_t magic_type; uint16_t target_object_id; }`
  (new; msg_id CommandCommon, msg_type `CommonType::Magic`; spell id raw, no +100). `PacketCommandCommonWithTime` is untouched
  (every `make_common_command` caller shares it).

Replies (`packet_motion.h`):
- `PacketResponseMotionConfirm { PacketHeader header; uint16_t seq; }` - msg_type `MotionConfirm`; replaces the header-only
  confirm for stop, Attack, GetItem, Magic. `MotionAttackConfirm` (1030) is retired (the client treated both alike).
- `PacketResponseMotionMoveConfirm { header; uint16_t seq; int16_t x; int16_t y; uint8_t dir; uint8_t stamina_cost; uint8_t occupy_status; int32_t hp; }` + map data.
- `PacketResponseMotionReject { header; uint16_t seq; int16_t x; int16_t y; uint8_t dir; uint8_t reason; uint16_t wait_ms; }`:
  one reject for every refusal. `PacketResponseMotionMoveReject` and code 1010 are retired: its appearance and status
  duplicate the NullAction broadcast the server already sends the owner (`game.cpp:1380`, `owner_send` for NullAction).
  `wait_ms`: for `too_fast` the time until the budget admits a request again, `debt_ms(now) - burst_allowance_ms` (`action_state.h:31,79`), clamped to uint16; else 0.
- `PacketResponseMotionHeader` is removed if nothing else uses it (grep: only the 4 confirm sites).

Events (`packet_event.h`), far/near routing unchanged:
- `PacketEventMotionAttack { header; uint16_t object_id; uint8_t dir; int8_t target_dx; int8_t target_dy; int16_t attack_type; }`
- `PacketEventMotionDamage { header; uint16_t object_id; uint8_t dir; int32_t damage; uint8_t attacker_weapon; uint8_t flags; }`
  for Damage and DamageMove (replaces `Short`).
- `PacketEventMotionMagic { header; uint16_t object_id; uint8_t dir; int16_t magic_type; }` (redefined).
- `PacketEventMotionDying { header; uint16_t object_id; uint8_t dir; int32_t damage; uint8_t attacker_weapon; int16_t x; int16_t y; }`
  (replaces `Move`). `PacketEventMotionShort` and `Move` are deleted once unused.

`version.h:54` `protocol_version` 2 -> 3. No release line moves.

## 4. Server changes (write area: server)

- `game.cpp` `client_motion_handler`: parse by msg_type into `motion_request` (+ `seq`, `magic_type`; target fields from the
  attack struct only).
- `action/action_pipeline.{h,cpp}`: `motion_request.seq`. **Decision: replies move into the pipeline.** New
  `action/motion_reply.{h,cpp}`: `confirm(game, client_h, seq)`, `reject(game, client_h, seq, reason, wait_ms)` (socket-error
  switch once). `refuse()` and the result-2 branch call `reject`. After `resolve` returns 1 the pipeline sends the confirm,
  except for Move/Run/DamageMove/AttackMove, whose MoveConfirm the move handler sends (it owns the map data). The order stays
  3.82: reply, then broadcast.
- Handlers: stop (`game.cpp:6644`), attack (`5308`, drop the `response` param), get_item (`item_manager.cpp:430`), magic
  (`magic_manager.cpp:134`) stop sending confirms. `client_motion_move_handler` (`game.cpp:1180`) gains `uint16_t seq` for
  MoveConfirm and, when blocked, returns `move_blocked` with a reason out-param instead of sending MoveReject: owner on the
  tile -> `blocked_entity`, HoldObject -> `held`, else `blocked_terrain`. The pipeline sends the reject, then the NullAction
  broadcast.
- Every request that reaches the pipeline gets exactly one reply: a handler 0 with the client alive, and an unknown route,
  get `reject(invalid)`. Killed / not-initialised early returns stay silent (the client is locked or loading).
- `send_object_motion_reject_msg` (`game.cpp:9571`) is deleted (folded into `motion_reply`); keep its `m_is_move_blocked = true`.
- Typed events: `send_event_to_near_client_type_a` builds Attack / Damage / Magic / Dying from v1..v3 in one place, both
  halves; `v1 == Sentinel::*` becomes `flags` with damage 0. `broadcast.cpp` `magic_payload` uses `request.magic_type` and
  drops the 10.
- `client_common_handler` case Magic (`game.cpp:6101`) casts `PacketCommandCastMagic`.
- Build lists for the new file: `Server.vcxproj`, `.filters`, `CMakeLists.txt`.

## 5. Client changes (write area: client)

- `action/action_controller.{h,cpp}`: owns the sequence. `uint16_t next_seq()` (wraps freely) and an in-flight ring (max 6) of
  `{seq, action, from_x, from_y, to_x, to_y, sent_at}` replace the bare `m_in_flight` count.
- **Stale rule = ring membership.** A reply whose seq is in the ring retires that entry and every older one (replies are
  ordered on one stream, so an older unanswered seq was dropped). A reply whose seq is not in the ring is stale: ignored,
  it never moves the player. `on_reject` clears the whole ring after handling the reject; so do `clear_in_flight()`
  (teleport, `game.cpp:5872`) and `reset()`. No wrap compare and no high-water mark are needed, so a long walk without a
  reject cannot age replies into "stale". This stops the cascade: after step N is refused, the later in-flight steps
  claim a wrong origin (or are still over budget), and their rejects find no ring entry.
- One send path: `packet_send_helpers.h` builders take `seq`; the 8 send sites go through one `CGame::send_motion(...)` that
  asks the controller for the seq and records the ring entry (no site builds a seq itself).
- `motion_response_handler` (`game.cpp:4783`): parse the typed replies, ring lookup, then reconcile; the MoveReject branch
  is deleted.
- Reconcile (section 6) in `action/reconcile.{h,cpp}` (new).
- `entity_motion.{h,cpp}`: `glide_from(float off_x, float off_y, uint32_t now, uint32_t duration)` (a `start_move_with_offset`
  without direction meaning). The camera follows the tile motion every frame (`screen_on_game.cpp:619-632`), so the two
  `m_Camera.snap_to` calls in the reject path (`game.cpp:4822,4889`) are removed.
- Glide survival (read, verified by code; live check in T3): the server sends NullAction to the owner right after a blocked
  reject (`game.cpp:1380`). The client calls `set_owner` for it only when the command is not Move/Run (`game.cpp` in
  `motion_event_handler`, about line 6230); `set_owner` resets a tile motion only when the entity leaves that tile
  (`map_data.cpp:617-619`) and starts a slide only for a server action, not NullAction (`map_data.cpp:968-981`). So a
  NullAction on the glide tile keeps the glide.
- `motion_event_handler` (`game.cpp:6088`): parse typed structs; `floating_text_manager.cpp:97,103` read `flags` instead of
  sentinels.
- `point_command_handler` sends `PacketCommandCastMagic`; the Magic motion sends `magic_type`.
- `agent_bridge.cpp` (DEF_CLAUDE_TESTING): journal `motion_sent` / `motion_reply` / `reconcile` with seq, reason, stale flag,
  tiles and mode; test command `motion_test` (`step dir` = send a predicted step skipping the client tile gate;
  `forge_origin`; `burst n`).
- Build lists for new files: `Client.vcxproj`, `.filters` (and the client CMake list if one exists).

## 6. Reconcile rules (client)

Always first: ring lookup; stale replies stop there. The **drawn** position is the predicted tile plus its current motion
offset. The correction is the Chebyshev distance from the drawn position to the server tile:
- 0: no movement change.
- up to `glide_max_tiles` = 1.5: relocate to the server tile (`set_owner` stop) and `glide_from` the drawn offset over
  `glide_ms` = 200 (SDL `move_correction_glide_seconds` 0.2; SDL glides under 1.0 tile). 1.5 covers a drawn position partway
  into a second predicted step. Both are tunables.
- beyond: snap (`bump`), as today.

| Reason | Position | Then |
|---|---|---|
| blocked_entity | glide | **re-path**: keep the destination and command, `set_prev_move_blocked(true)`, bump sound; up to 3 consecutive retries, then stop |
| blocked_terrain | glide | stop, bump sound (3.82 MoveReject) |
| bad_origin | glide / snap | keep the destination, re-plan from the server tile (counts toward the 3 retries) |
| too_fast | glide | **wait**: controller locked until now + `wait_ms` (at least `turn_floor_ms`), then resume to the destination (3 retries) |
| held | glide | stop (the server holds; a new click retries) |
| knockback_invalid, invalid, unspecified | glide / snap | stop |

Controller: `on_reject` keeps the current unlock (`m_sent_at + turn_floor_ms`) unless `wait_ms` is longer. The retry counter
resets on any confirm. User-visible change from 3.82: `bad_origin` and `blocked_entity` keep walking instead of stopping.

## 7. Commit cycles

Wire-neutral refactors go first, one area each, so the wire change itself is small. A wire change needs both sides in the
same commit: that cycle is three sequential editor passes (shared, then server, then client), each editor guarding only its
own files, one build of both, one review over the combined diff, one commit. **Coordinator question:** whether three
`bak.py` guards may commit as one cycle (`workflow.md` does not say); each pass alone is within Mode 1. Do not deploy
between passes. Temporary duplicate struct names were rejected (dead code between commits, d-049 spirit).

| # | Area | Wire | Content | Files (est.) | Tests |
|---|---|---|---|---|---|
| C1 | shared | same | `motion_reject`, `damage_flag` in `action_result.h` | 1 | build |
| C2 | server | same | `action/motion_reply.{h,cpp}`; every reject through it (old layouts); move handler returns the blocked reason, the pipeline sends MoveReject + NullAction; reasons logged; `send_object_motion_reject_msg` folded in | 9 (pipeline h/cpp, motion_reply h/cpp, game.cpp/h, vcxproj, filters, CMakeLists) | smoke walk |
| C3 | server | same | confirms sent by the pipeline; handlers stop; attack drops `response`; a dropped request gets MotionReject (behaviour change: today silent) | 5 (pipeline, game.cpp/h, item_manager, magic_manager) | smoke |
| C4 | client | same | ring + one `send_motion`; replies retire the oldest entry (no seq yet); ring cleared on reject / teleport / reset | 4 (action_controller h/cpp, game.cpp/h) | T2 baseline |
| C5 | client | same | journal records + `motion_test` | 2-3 (agent_bridge cpp/h, game.cpp) | baseline T2, T3 (snaps today), T4, T9 |
| C6 | all | **v3** | section 3 requests and replies; `protocol_version` 3; server parse + seq in replies; client seq on send, ring match by seq | shared 5, server 4, client 3 | T1, T2, T4 |
| C7 | client | same | reconcile rules (section 6), `glide_from` | 9 (reconcile h/cpp, entity_motion h/cpp, action_controller h/cpp, game.cpp, vcxproj, filters) | **T3 (done-when)**, T4, T9 |
| C8 | all | v3 or v4 | G3: typed events, `PacketCommandCastMagic`; server builders + common handler; client parsers + floating text | shared 2, server 3, client 2 | T5-T8 |
| C9 | shared/server | same | delete dead structs and `Confirm` codes; move `Sentinel` server-side or leave for the call-site ticket | 2-3 | build |

C8 keeps `protocol_version` 3 **only if** no build left DEV between C6 and C8; otherwise bump to 4 (Coordinator decides).
`CHANGELOG.md` after each commit.

## 8. Live test plan

d-051: the Coordinator deploys and runs the one server; agents run scratch client copies, muted, bridge ports 8891-8898.
- **T1 login gate:** a protocol-2 client is refused ("protocol 2 differs from ours (3)", `login_server.cpp:66-68`); a fresh
  client logs in.
- **T2 walk:** walk_to 20 tiles. Journal: seq strictly increasing, each confirmed in order, ring empty at the end, no rejects.
- **T3 rejected move glides back (done-when):** client A runs `motion_test step <dir>` into a known blocked terrain tile, then
  into the tile client B stands on. Journal: one `motion_reply` reject (`blocked_terrain`, then `blocked_entity`) and one
  `reconcile mode=glide` each; frame_trace offset falls monotonically to 0 over about 200 ms with no single-frame camera
  jump; final tile = server tile; screenshots at 0 / 100 / 250 ms. Realism check: A and B walk into the same tile together
  10 times; every reject glides.
- **T4 stale cascade and wait:** `motion_test burst 8`. Expect one live `too_fast` reject with `wait_ms` > 0, the later
  rejects logged as stale (no second glide), the walk resumes, **no disconnect**: each timing refusal adds 1000 to a level
  that drains 1 per ms and disconnects above 10000 (`action_state.h:51-52`), and 8 requests give at most about 6 refusals.
  A burst above 11 in one second is expected to disconnect: do not run one. `forge_origin`: one `bad_origin`, glide or
  snap, re-plan.
- **T5 attack:** 10 swings on an NPC; confirms by seq; client B sees A face and hit the right tile.
- **T6 magic:** targeted spell on an NPC; the server uses `target_object_id`; B sees the cast name from `magic_type`.
- **T7 damage flags:** an immune hit and a failed cast still show their floating texts.
- **T8 knockback:** a DamageMove is confirmed; a forged one draws `knockback_invalid`.
- **T9 feel:** Quick Actions on and off, walk cadence and slide (HH-0141 frame_trace) match the C5 baseline.

## 9. Not in scope

- Server-clock cooldowns replacing the `time_ms` checks: in the overhaul plan P3 line, **not** in the HH-0134 goals;
  `time_ms` stays on the wire. Coordinator to file or fold in.
- Changing the `send_event_to_near_client_type_a` call-site signature (80 sites) and the NullAction full-packet shape.
- Panning (`request_panning_map_data_request` reuses `Confirm::MoveConfirm`, `game.cpp:10934`).
- `EventCommon`, `NearTypeB`, item and effect messages; remote-entity glide and motion clocks (HH-0140).
- Real message-length checks: `PacketCast` callers pass `sizeof(T)` as the size (`packet_helpers.h:20`), so it checks nothing.
- The self-attack event naming a spell from `m_magic_cfg_list[value3]` (`game.cpp:6277`): kept as is, intent unverified.

## 10. Risks

- Server `game.cpp`, `game.h`, `client.h`, `client.cpp`, `combat_manager.cpp` have uncommitted edits and live `.bak_` guards
  from other tickets (HH-0193 and others); client `game.cpp` too. Sequence the server and client passes after those commit.
- A layout mismatch fails silently (no length checks): rebuild and redeploy both sides together; the bump makes a stale
  client fail at login instead.
- A request the server accepts after the client cleared its ring (rare: a later in-flight step that happens to match the
  server tile) leaves a desync; the next request draws `bad_origin` and the glide heals it.
- C3 changes feel slightly: a dropped request (bad direction) now draws a reject and a snap where it was silent.
- Aside, unverified: `client_motion_move_handler` indexes the tile as `dX + dY * m_size_y` (`game.cpp:1326`, also 2996,
  3788, 10352) where `CMap::get_moveable` uses `m_size_x` (`map.cpp:287`): wrong tile on non-square maps. Separate ticket.

## 11. Files touched (estimate)

shared about 7 (`packet_request.h`, `packet_motion.h`, `packet_event.h`, `packet_response.h`, `entity/action_id.h`,
`game/action/action_result.h`, `version.h`); server about 11 (`game.cpp`, `game.h`, `item_manager.cpp`, `magic_manager.cpp`,
`action/action_pipeline.{h,cpp}`, `action/motion_reply.{h,cpp}` new, `action/broadcast.{h,cpp}`, build lists x3); client about
12 (`game.cpp`, `game.h`, `packet_send_helpers.h`, `action/action_controller.{h,cpp}`, `action/reconcile.{h,cpp}` new,
`entity_motion.{h,cpp}`, `floating_text_manager.cpp`, `agent_bridge.{h,cpp}`, build lists x2).
