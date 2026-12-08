# HH-0750 quick wins, ranked by gain over risk

Numbers: see `measurements.md`. Gains are estimates until a 30-minute Perf read at 200 bots confirms them.

## QW0. Measure in Release, in a quiet window (no code)
- Cost now: every figure is Debug (`/Od`, debug STL with iterator checks); 72% of over-tick ticks fall in bursts that
  track other machine load (measured share; cause unverified).
- Fix: Coordinator builds `-Config Release` (DEV) for BotHost through build_slot, swaps it into
  `.claude/scratch/pm/bothost_side/`, and reads Perf for 30 min with no builds or digests running; then 30 min with a
  build running, to measure the contention directly.
- Expected gain: Release STL-heavy code commonly runs 3-10x faster than MSVC `/Od` with iterator debugging (general
  experience; unverified here). If it holds, 200 bots fall to about 1-3 ms per tick and the ticket target is met
  without threads.
- Risk: low. DEV Release is allowed (derived: `bin/bot_host/Release/` exists from 14:07; `versioning/environments.md`
  not read). Release builds run `gen_release_seed.py --mode ensure` (`BotHost.vcxproj:246-248`); DEV is allowed and a
  Debug server admits any client (`versioning/build-proof.md:18-19`). Loses the Debug fault injection
  (`bot_population.cpp:424-426`) for that run only. Files: none.

## QW1. Keep builds from starving the bot host (tooling, small; only if QW0 loaded run shows it)
- Cost now: bursts give 72% of the over-tick ticks (measured); only 5 of 12 bursts precede a commit, so builds are one
  suspect among whole-log readers and clients (unverified). Do QW1 only if the QW0 run with a build shows the burst.
- Fix: `.claude/tools/build_slot.py` starts the build at below-normal priority (it already binds half the CPUs), or
  the side host runs at above-normal priority. Std-library only, no bot host code.
- Gain: up to 72% fewer over-tick ticks (derived upper bound). Risk: low; builds a little slower under load.

## QW2. Per-phase timers and a slow-tick line (needed before any code fix)
- Cost now: 8.8 ms per tick unexplained; spikes unattributed.
- Fix: in `bot_perf` add rolling stats per phase of `run_agent` (session.update, the update_* passes at
  `bot_population.cpp:348-352`, pvp_step, task update, navigator plan with expansions) and one log line for any tick
  over 50 ms naming the slowest bot, its phase and, for a plan, its expansions. Thresholds in bots.json perf (d-167).
- Gain: none by itself; it ranks the fixes below. Risk: low (one steady_clock read per phase per bot, about 2 us per
  tick per phase in Release; derived). Files: `bot_perf.h`, `bot_population.cpp`, `bot_navigator.cpp`, `bot_config.*`.

## QW3. A* cost and budget (likely spike source, unverified)
- Cost now: up to 60,000 expansions per first search (`bot_config.h:891`), repeated when the shunned search fails
  (`bot_navigator.cpp:559-564`); each neighbour a `std::function` plus up to three hash lookups
  (`bot_world_view.cpp:581-587`). Derived 60-240 ms in Debug for a failed full search.
- Fix: (a) a first-search budget scaled by distance (for example 50 x Chebyshev distance, floor 2,000, cap
  plan_expansions), bots.json keys; (b) before a search, stamp the view blockers into the finder generation array
  (one pass over the entities in view) and test that array instead of calling the filter per neighbour; (c) give the
  shunned attempt a smaller budget than the plain one (a failed shunned search says nothing about the plain one, which
  admits more tiles).
- Gain: removes the full-map failed searches; per-expansion cost down roughly 3-5x (derived). Risk: medium (pathing
  behaviour; a long walk with a tight budget fails where it found a way before). Files: `bot_path.cpp/.h`,
  `bot_navigator.cpp`, `bot_config.*`.

## QW4. Logger: level gate and no flush per line
- Cost now: 143 lines/s, 43% DEBUG, each written three times with two flushes under one mutex
  (`log_backend.cpp:42-91`). Per-tick cost unverified (likely under 1 ms, derived).
- Fix: a minimum level in bots.json (default log; DEBUG on demand); flush files on warn/error and once a second, not
  per line. The shared backend serves client and server too: either a backend option or a bot-host override in
  `bot_log.cpp`. Format only after the level check (`log.h:17-42`).
- Gain: about 43% fewer lines and about 290 fewer syscalls per s (derived); removes the main lock contention source
  for threads. Risk: low; the digest tools read DEBUG lines (check `.claude/tools/bot_digest/digest.py` first) and a
  crash loses up to a second of log.

## QW5. File I/O off the tick
- Cost now: knowledge saves about 0.67 per s with create plus rename (derived), reports flush (`main.cpp:299`, outside
  the timed update but delays the next tick), shared-pool upkeep, CSV rows. Costs unverified; spike candidates on a
  busy disk or a virus scanner.
- Fix: serialise on the tick (string), write on one std::thread writer queue (rename there). Same files, same format.
- Gain: unverified, removes disk latency from the tick. Risk: medium (save on shutdown must drain the queue; ordering
  per file). Files: `bot_knowledge.cpp`, `bot_brain.cpp`, `bot_reports.cpp`, new small writer in the bot host.
