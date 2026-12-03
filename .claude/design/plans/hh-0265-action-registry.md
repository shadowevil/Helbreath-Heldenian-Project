# HH-0265: action-handler registry

_Plan, 2026-11-28 (Opus planner, read-only; saved by the PM). Goal: HH-0130 G7 S2, "adding an action is one table row
plus one resolver". There is no wire change and no `protocol_version` bump. Line numbers are as of 2026-11-28; in both
`game.cpp` files, find a site by its function name first._

## Switch list (verified)

| # | Site | Folds into |
|---|---|---|
| S1 | server `entity_stream.cpp:53 op_for`; client `game.cpp:6286 action_of` | shared `wire_op` |
| S2 | `action_timing.h:32 animation_frame_time_ms` | shared `frame_mod` |
| S3 | `action_timing.h:91` Move/Run case in `action_duration_ms` | shared `step` |
| S4 | `action_pipeline.cpp:48 motion_routes` (`array<8>`) | server row |
| S5 | `action_pipeline.cpp:93 honest_minimum_ms` | shared `budget_rule` |
| S6 | `action_pipeline.cpp:122 burst_allowance_for` | shared `burst` |
| S7 | `action_pipeline.cpp:194 resolve()` | server `resolve` |
| S8 | `action_pipeline.cpp:228`, `:246 emit_accepted` | server `before` / `after` |
| S9 | `broadcast.cpp:43 payload_routes` (`array<3>`) | server `payload` |
| S10 | server `game.cpp:1210 client_motion_handler` attack/magic parse | shared `request_shape` |
| S11 | `action_pipeline.cpp:302` DamageMove knockback claim | server `gate` |
| S12 | `action_controller.cpp:76 begin`, `:37 unlock_path_of` | shared `lock_rule` |
| S13 | `game.cpp:5577 send_motion` | `request_shape` |
| S14 | `game.cpp:5696-5900 process_motion_commands` execute blocks | client `execute` |
| S15 | `game.cpp:5645` (player types above 6 cannot Run, Magic or GetItem) | client `polymorph_ok` |
| S16 | `game.cpp:5046`, `:5069`, `:5122`; `map_data.cpp:117` (Move or Run) | `step` |
| S17 | `map_data.cpp:99`, `:867`, `:936`, `:986`, `:1039`, `:1094`; `entity_motion.cpp:251` | `action_def::moves` |
| S18 | `map_data.cpp:584` (use the tile the update names) | client `places_by_tile` |
| S19 | `screen_on_game_draw_objects.cpp:372`, `:718` | client `draw` |
| S20 | `game.cpp:6223 motion_event_handler` reactions | client `on_event` |
| S21 | `animation_data.cpp:34 action_names` (`array<10>`); `dialog_box_debug_menu.cpp:77` | shared `name` |
| S22 | client `TotalAction = 15` (`action_id_client.h:9`); server `TotalAction = 10` (unused) | size deduced from the table; delete the server copy |
| S23 | `network_messages_combat.cpp:236` (cancel a cast) | `interruptible` |

These stay as extras:

- **`entity_parts_of` and `entity_op_forbids_body`** (`packet_entity.h:137`, `:169`): keyed by wire op; appear and leave have no action row.
- **The Run-to-Move downgrade without stamina** (`action_pipeline.cpp:288`): a rule of Run.
- **The Dying and NullAction state checks** in `map_data`.
- **The Move `frame*2` owner list** in the focus draw.
- **The NPC front doors:** `npc_move`, `npc_attack`, `npc_knockback` (P4).
- **The agent bridge's raw `make_motion`:** a deliberately malformed test packet.
- **`legacy_frame_events`:** data keyed by action.

## Design

### Shared row (`action_def.h`)

New columns, all enums or plain values with no pointers:

- `name`
- `step`
- `frame_mod` (`none`, `attack_delay`, `magic_mastery`)
- `lock_rule` (`turn_floor`, `step_chain`, `swing`, `slide_then_frames`, `frames`)
- `budget_rule` (`none`, `step_chain`, `swing8`, `frames`)
- `burst` (`normal`, `attack`)
- `wire_op`
- `request_shape` (`plain`, `attack`, `magic`)

Other changes:

- The table becomes `std::to_array`, so its size is deduced.
- `honest_minimum_ms` moves into `action_timing.h` as a `constexpr` function. The client lock and the server budget then read the same rules and cannot drift apart.
- These are enums, not formulas: AttackMove's budget is the 8-frame swing, not its 13 frames.

### Server table (`server/action/action_handlers.{h,cpp}`)

- Each row is `{id, gate, resolve, before, after, payload, kill_check, charge_failed, confirm}`, all plain function pointers.
- A `static_assert` checks that every action the client can request has a row.

### Client table (`client/action/action_handlers.{h,cpp}`)

- Each row is `{id, execute, draw_player, draw_npc, on_event, places_by_tile, polymorph_ok}`.
- The draw fields are member pointers to `CPlayerRenderer::draw_*` and `CNpcRenderer::draw_*`.
- The table replaces the draw dispatch only. The draw bodies stay as the client's resolvers.

## Adding an action afterwards

**A) A swing style with its own id that reuses the attack wire op.** Remote clients see Attack. Four code places, no new functions:

1. the enum value (`action_id.h`);
2. a shared row with `wire_op=attack`, `request_shape=attack`, `lock_rule=swing`, `budget_rule=swing8`, `burst=attack`;
3. a server row that reuses the attack resolver;
4. a client row that reuses `execute_swing` and `draw_attack`.

The clip itself goes in `animations.json` (data).

**B) An action with its own wire op.** About 8 places:

- items 1-4 of A;
- an `entity_op` value, plus its `entity_parts_of` and `forbids_body` cases;
- a `protocol_version` bump (the decoder refuses unknown ops);
- one server resolver;
- one client execute function and two draw functions, plus the art.

## Cycles

### Live battery for every cycle

Two clients: A acts and B watches. Use `hb_walk_to`, `hb_click_entity`, the `motion_sent` journal and `frame_trace`.

- **A acts:** walks 10 tiles, runs 10, swings 10 times at an NPC, casts once, picks up an item, and takes a knockback.
- **B watches:** A slides and animates.
- **Rejects:** `forge_origin` gives `bad_origin`, and `burst n=8` gives `too_fast` with a wait.
- **Security log:** stays clean during honest play.

### No-feel-change check

- **Compile time:** C1 pins literal values for every row and every status combination (attack delay 0-5, frozen, magic mastery), covering duration, slide, frame time, honest minimum and burst.
- **Live:** C1 saves a baseline of the `motion_sent` intervals and the `unlock_path` bits. Each later cycle's median per action must be within one frame of the baseline, and its unlock bits must be identical. The baselines are walk 560, run 312, magic 1408 and pickup 300 ms, plus the swing.

### Cycle table

| Cycle | Files | Content | Test |
|---|---|---|---|
| C1 | `action_timing.h`, `action_pipeline.cpp` | extract the `constexpr` honest minimum; pin all values | build, battery, save the baseline |
| C2 | `action_def.h`, `action_timing.h`, `action_pipeline.cpp`, `entity_stream.cpp`, client `game.cpp` (`action_of` only), `animation_data.cpp`, `dialog_box_debug_menu.cpp`, `action_id_server.h` | shared columns; fold S1-S3, S5, S6, S21, and the server half of S22 | battery, timing, animations load, B sees A |
| C3 | server `action_handlers.h/.cpp`, `action_pipeline.cpp`, `broadcast.cpp/.h`, server `game.cpp`, server project files | fold S4, S7-S11 | rejects, knockback, super-attack count, cast interrupt |
| C4 | `map_data.cpp`, `entity_motion.cpp`, `action_controller.cpp`, client `game.cpp`, `network_messages_combat.cpp` | fold S12, S13, S16-S18, S23 | timing, remote slide chaining, quick actions |
| C5 | client `action_handlers.h/.cpp`, `screen_on_game_draw_objects.cpp`, client `game.cpp`, client project files | fold S15, S19, S20 | every animation, focus highlight, cast name and damage text |
| C6 | client `game.cpp`, `game.h`, `action_handlers.h/.cpp` | fold S14 alone, keeping the order send, predict, `set_owner`, `begin` | full battery, illusion movement, logout cancel |
| C7 | `action_id_client.h`, `animation_data.h`, `agent_bridge.cpp`, `.claude/docs/architecture.md` | deduce `TotalAction`; document how to add an action | JSON validation, bridge `anim` range |

Each cycle deletes the switches it replaces (d-049).

## Risks

- **Focus draw.** It has no GetItem case (`:718`). Folding the switch would start drawing it, which is a visible change.
- **The `map_data.cpp:584` list.** It differs from the wire `pos` part: it includes Damage and omits GetItem. Keep its membership exactly.
- **`emit_accepted` order.** The side effects before and after the broadcast keep 3.82's order.
- **Renderer member pointers.** They must build on Windows and Linux; check the Linux build in C5.

## Open questions (user)

1. Align the `:584` list with the wire `pos` part, or keep it as it is?
2. Should the focus highlight start drawing GetItem?
3. Is shrinking `TotalAction` from 15 to 11 acceptable? This also narrows the bridge's `anim` range.
4. Should a new swing style be its own action id (case A), or only an `attack_type` value, which needs no rows?
