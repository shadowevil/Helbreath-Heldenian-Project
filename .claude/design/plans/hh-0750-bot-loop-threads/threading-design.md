# HH-0750 worker-thread design

Do this only if QW0-QW4 leave 200 bots over 1% of ticks, or for the 400-bot target. Paths are under `sources/bot_host/`.

## Shared-state audit (verified by reading unless marked)

| State | Where | Verdict |
|---|---|---|
| bot_agent, session, brain, navigator, world_view, task, agent.random, social RNG, crowd memory (HH-0740) | `bot_population.h`, `bot_brain.h:416`, `bot_social.cpp:72-82` | per agent: safe if one shard owns the agent (task_context holds only the own agent plus shared world, `bot_population.cpp:367`) |
| Path finder scratch (seen, closed, cost, parent) | one shared, `bot_navigator.h:101-108`, `bot_path.cpp:17-36` | per-shard copy (about 1.6 MB per 300x300 map, derived) |
| Map cache (lazy load on first use) | `bot_map.h:81-95` ("Main thread only") | preload every map at start, and a mutex on get anyway (a miss still inserts, `bot_map.cpp` get); grids are read-only |
| Spot catalogue (lazy build) | `bot_spots.cpp:66-68,151-153` | build before workers start; read-only after |
| world_data, game_data, config, chat_book | const refs (`bot_navigator.h:106`, `bot_brain.h:161`) | safe (read-only) |
| invite_board (party invites by target, HH-0670) | `bot_population.h:176`, `bot_party.h:142-149` | needs a mutex (small, rare calls) |
| Population counters, task-failure map, m_entered | `bot_population.cpp:339,458` | per-shard counters, merged by the main thread |
| perf() singleton | `bot_perf.h:166-171` ("Main thread only") | per-shard bot_perf for samples, merged into the report on the main thread |
| Malformed-message static set | `bot_character.cpp:713` ("Main thread only") | mutex |
| Report book | `bot_reports.cpp:452-814` mutex | safe, but its locator walks every agent (`bot_population.cpp:149,157-176`, called at `bot_reports.cpp:607`): data race; pass the reporting bot place in, or locate only within the caller shard |
| Thought stream | `bot_thoughts.cpp:200-246` mutex | safe; thought server thread already reads it |
| Logger | `log_backend.cpp:44` mutex | safe, but held over two flushes per line: QW4 first or shards serialise on it |
| Shared pools (HH-0744 lock is a file lock between hosts, not a mutex) | `bot_shared.cpp:1237`, used only by `bot_population.cpp:103,183,782` | main thread only (no bot reads them today) |
| net_service: io thread, per-link queues with mutex, asio::post | `bot_net.cpp:45-59,502,555-615` | send/poll safe from any one thread per link; `open()` bumps `m_next_link_id` unsynchronised (`bot_net.h:143`, `bot_net.cpp:536`): atomic |
| Other function statics | `bot_chat.cpp:87`, `bot_game_data.cpp:382`, `bot_spots.cpp:53`, `bot_world_db.cpp:67` | const empty vectors: safe |
| Remaining files | not every .cpp was read | step 1 greps statics, `mutable`, singletons once more (unverified) |

## Design
- Fork-join per tick. The main thread keeps the tick pacer (`main.cpp:59-75`) and does, in order: shared pools
  update, release the shards, wait, then the serial work: session end bookkeeping that touches population state,
  `schedule()` (login pacing, waves, leavers), CSV and progress rows, force-logout, Perf merge and lines, reports flush.
- N worker std::thread objects (std::jthread is fine; std only, d-194), started once and parked on a
  std::barrier or a counter plus condition_variable per tick. Thread count 1 runs the same shard path on one worker:
  no second backend (d-049).
- Shard assignment: agent index modulo N when the agent is created; an agent never moves. Static is enough: per-bot
  cost is near uniform (44 us avg, derived) and 200 bots per few shards average out.
- Per-shard: path_finder, bot_perf sample rings, counters, a vector of session-end events handed to the main thread.
- Agent work that must stay serial (on_session_end touching population lists, report locator) becomes an event the
  shard queues and the main thread applies after the join.
- bots.json: `population.worker_threads` (1..16, default 1 until measured, then the measured best), validated like
  the other ranged keys (d-167, `bot_config.cpp` visit()).
- Logging order across shards is interleaved per line; each line keeps its bot name, so the digest is unaffected
  (check digest.py for order assumptions).

## Build steps (each: Release, 200 bots, 30 min Perf read on a quiet machine, compared with the previous step)
1. Audit pass: grep statics, singletons, `mutable`; preload maps; build the spot catalogue at start. Perf unchanged.
2. Per-agent state check: move population counters, perf samples and the path finder into a shard object, still
   one thread. Perf unchanged (within noise).
3. Serial events: session end and locator through the shard event list. Perf unchanged.
4. Locks: invite_board, malformed set, atomic link id; logger fixed by QW4. Perf unchanged.
5. Workers: N threads, fork-join, worker_threads key. Perf with 1, 2, 4 threads; pick the default.
6. Load test: 400 bots with the default, half the CPUs (d-128 spirit). Done when under 1% over at 200 and the 400-bot
   run holds (ticket done-when).
