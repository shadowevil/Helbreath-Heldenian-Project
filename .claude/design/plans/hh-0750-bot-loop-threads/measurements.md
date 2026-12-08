# HH-0750 measurements

Window 18:57:00-20:05:00 of `.claude/scratch/pm/side/bothost_run_1813.log` unless stated. Measured with python
one-liners that were not saved (the scratch folder `.claude/scratch/researcher/hh0750/` is empty). Perf figures are min/avg/p95/max (`sources/bot_host/bot_perf.h:131`), so
the ticket "median 14.7 ms" is the avg column of one window.

## Build and machine
- Side host is Debug: measured for the exe in `bothost_side/` now (19:53 copy, size match, NDEBUG-only string); derived
  for the 18:13-20:10 run (its exe was replaced at 20:10; the only Release build is from 14:07). Release config: `/O2`, `/MT`, `NDEBUG`
  (`BotHost.vcxproj:90-94`). A Debug server admits any client (`.claude/docs/versioning/build-proof.md:18-19`), so a
  DEV Release bot host can log in to the Debug side server (derived from the doc; not tried).
- 20 logical CPUs (measured, Win32_Processor). Two servers, the bot host and builds share them.

## Tick cost
- 138 windows: 6.43% of ticks over 20 ms (measured).
- 23 burst windows (over > 10%) hold 72% of all over-tick ticks; their mean tick is 15.7 ms (measured).
- 115 calm windows: 2.13% over, mean 8.84 ms, median window max 123 ms (measured).
- Brain update (`bot_brain::update`, `bot_population.cpp:345`) is about 0.00 ms avg, n about 9,900 per s (measured);
  the cost is in the untimed rest of `run_agent` (`bot_population.cpp:308-440`): `session.update`, the five
  `update_*` passes (348-352), `pvp_step`, `wants_escape`, `task->update` (unverified split).
- 3 bots: 0.17 ms avg (measured, 18:14 Perf line), about 57 us per bot; 200 bots about 44 us per bot (derived):
  cost is linear in bots, no sign of quadratic crowd cost in the calm windows.

## Burst windows: not the bots
- Per-window counts of log lines, walk starts, cancels, swings, targets, casts, party lines: correlation with the
  over-tick share 0.03-0.08 (measured). The worst window (19:24:58, 47%) and a best one (19:37:59, 0.5%) log the same
  work (4,400 vs 4,422 lines, 1,150 vs 1,112 walk starts).
- Bursts last 30-60 s, about every 4-6 min (19:03, 19:05, 19:09, 19:14, 19:19, 19:24, 19:28, 19:33, 19:41, 19:45,
  19:51, 20:03). Code commits at 19:06:59, 19:17:03, 19:26:22, 19:34:45, 19:53:19 each follow a burst by 1.5-3 min
  (build plus review): 5 of the 12 bursts are followed by a commit. Surviving build artifacts show a server compile
  at 19:34 only (later builds overwrite them). Bot digest outputs (`.claude/metrics/bot_digest/`, every 10 min at
  :07/:17/...) do not line up: 19:37 and 19:57 are calm windows.
- run5 (older host build): a burst at 16:01:33 one second after a bot digest commit; 82-93% over at 16:09-16:11.
- Conclusion: other load on the machine (builds at half the CPUs, d-128; whole-log readers such as
  `.claude/scratch/pm/side/measure.py` over the 100 MB log; test clients); which one is unverified. A quiet-window run (no builds or digests for 30 min) settles it.

## Single-tick spikes (100-300 ms)
- 486 gaps over 100 ms between consecutive log lines (measured), not periodic at 5, 10, 15, 30, 60, 120 or 300 s
  (measured phase histograms flat). That rules out host-wide periodic work (pool upkeep, report flush, CSV rows, Perf
  lines) but not the knowledge saves: each bot has its own 5-minute timer (`bot_brain.h:76`), so they are staggered.
- Lines before a gap show no lift over their base rate (max lift 2.9 on 18 cases); lines after a gap are "walk done"
  4-5x their base rate: queued step confirmations released by the stall, a consequence, not a cause (derived).
- Unattributed. Candidates: OS descheduling under load; A* worst cases; knowledge saves and other file I/O (below).

## Path planning
- Successful plans 21.8 per s, 1.05 per walk (measured from "plans N" in walk-end lines, `bot_navigator.cpp:443`);
  failed searches are not counted or logged; "no path" walk failures 15 in 68 min (measured).
- One shared `path_finder` for every bot (`bot_navigator.h:101-108`). Each neighbour costs a `std::function` call and up
  to three hash lookups (`world_view::blocked`, `bot_world_view.cpp:581-587`), plus `in_hazard` when shunning
  (`bot_navigator.cpp:561`). A first search may expand 60,000 nodes (`bot_config.h:891`), twice when the shunned search
  fails (`bot_navigator.cpp:559-564`), four searches with a wrong turn (619-643). At an assumed 1-4 us per expansion in
  Debug, a failed first search costs 60-240 ms (derived from an assumption; unverified). Matches the spike size but
  the log cannot show it.

## Logging
- 143 lines/s avg, p95 175, max 216; 17 KiB/s; 43% DEBUG (measured). Top shapes: swing lines (15%), walk lines.
- Each line: two std::format calls plus one for the timestamp, a console write, the channel file write plus flush,
  and the main file write plus flush, all under one mutex (`sources/dependencies/shared/log/log_backend.cpp:42-91`):
  about 290 flushes per s (derived). No level filter: DEBUG always runs (`log.h:38-42`). The console is redirected to
  bothost.log, so every byte is written three times (bot_host.log 312 MB, bot_brain.log 180 MB measured at 20:08).
- Cost per tick unverified; likely under 1 ms per tick at 3 lines per tick (derived), but the flushes are syscalls on
  the tick and block shards on one mutex once threaded.

## File I/O on the tick
- Knowledge save: JSON dump (about 7 KB, measured avg file size) plus create, write, close, rename, every 5 min per bot
  and on events (`bot_brain.cpp:128-133`, `bot_knowledge.cpp:385-473`): about 0.67 per s at 200 bots (derived).
- Shared pools upkeep every save_seconds on the tick (`bot_population.cpp:183`, `bot_shared.cpp:1237`); reports flush
  every 5 s (`bot_config.h` report_settings); CSV rows each minute (`bot_population.cpp:199-208`). Costs unverified.
