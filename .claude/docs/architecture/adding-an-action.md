# How to add an action

Read before adding a player action or changing an action's timing, wire op or lock rule (HH-0265). The action registry is three tables, one per layer, each checked at compile time against the one above it. Written 2026-11-28 from the final code.

## The three tables

**Shared row** (`sources/dependencies/shared/game/action/action_def.h`, `action_defs`, one `action_def` per action id). Ids are sparse (Dying = 10, NullAction = 100), so look rows up with `find_def()`, never index. What each column does:
- `id`, `max_frame`, `frame_time_ms`, `loops`: the clip timing both sides agree on; `moves`: crosses a tile while it plays.
- `hit`, `interruptible` (taking damage cancels it), `blocking` (no quick-turn while it plays), `post_action_hold_ms`.
- `name`: the key in `data/general/config/animations.json`; empty means no clip (NullAction). The client's `TotalAction` is one past the highest named id, deduced in `sources/client/action_id_client.h`.
- `step` (`step_kind`): Move and Run only; `is_step(id)` reads it.
- `frame_mod`, `budget_rule`, `burst`: how the per-frame time is modified, how the server's honest minimum is counted, and which burst allowance applies.
- `wire_op`: the `entity_op` the action travels as in EntityUpdates; one op per row.
- `request_shape`: which CommandMotion struct the request arrives as (plain, attack, magic).
- `lock_rule`: how the client controller locks the player after sending; the server's budget assumes it.
- `places_by_tile`: an offset-id update of it places the entity on the tile it names.

**Server row** (`sources/server/action/action_handlers.cpp`, `handlers`; type in `action_handlers.h`). One row per action a client may request: `gate`, `resolve` (the existing handler), `before`/`after` around the broadcast, `payload`, `kill_check`, `charge_failed`, `confirm`. Server-only actions (Damage, Dying, NullAction) have no row; list them in `server_only()`.

**Client row** (`sources/client/action/action_handlers.cpp`, `handlers`; type in `action_handlers.h`). One row per shared row: `execute` (the local player's command, `CGame::execute_*`), `draw_player` and `draw_npc` (both or neither), `draws_focus`, `on_event` (reaction when an entity update carries it), `polymorph_ok`.

## Steps, and what forces each

1. Add the id to `sources/dependencies/shared/entity/action_id.h` (`Type`) and a row to `action_defs`. Forced by: nothing yet; this starts the chain.
2. Server row, if clients request it. Forced by `covers_shared_table()` (every non-server-only shared action needs a row with a `resolve`) and `shapes_match_readers()` (a row reading attack or magic fields needs that `request_shape`).
3. Client row. Forced by `matches_shared_table()` (one client row per shared row, same count), `draws_are_paired()`, and `requests_execute()` (a budgeted action, or DamageMove, needs an `execute`).
4. Update the `handlers.size()` and `action_defs.size()` static_asserts and add the `row_is` / `columns_are` / `client_columns_are` pins for the new row; each pin documents the value.
5. Clips go in `animations.json` (data). `animation_data.cpp` `named_actions_fit()` and the deduced `TotalAction` keep a named id inside the clip arrays; the static_assert on `TotalAction` in `action_id_client.h` needs the new count. Keep named ids dense: `TotalAction` is the highest named id + 1, so a sparse id (say 50) widens every per-owner clip array to 51.
6. `wire_ops_unique()` refuses two rows on one wire op.

## Own wire op and `protocol_version`

A swing style is an `attack_type` value, not an action and not a row: it rides the existing Attack action and op. Add a row only for an action that remote clients must tell apart on the wire.

A new action needs its own wire op when its EntityUpdates entry must differ from every existing op. Then also add: the `entity_op` value and its `entity_parts_of` and `entity_op_forbids_body` cases (`packet/packet_entity.h`), one server resolver, one client `execute_*` plus two draw functions, and the art. **Bump `protocol_version`** (`sources/dependencies/shared/version.h`): the decoder refuses unknown ops, so an old client cannot talk to a new server. Rebuild both sides. Never bump a release without the user's decision (CLAUDE.md, Versioning).
