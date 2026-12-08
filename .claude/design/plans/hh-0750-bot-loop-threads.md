# HH-0750 bot host loop: quick wins and worker threads (index)

Researcher, 2026-12-07, HEAD 515d51cb (bot host sources as of 0b49cefb). Evidence: the side bot host log
`.claude/scratch/pm/side/bothost_run_1813.log` (18:13-20:10, 190-200 bots, 138 Perf windows 18:57-20:05) and
`bothost_run5.log` (14:53-16:29). Every number is tagged measured / derived / unverified.

## Verdict in four lines

1. **The side host is a Debug build** (measured for the exe there now; derived for the 18:13 run, whose exe was replaced at the 20:10 recycle; Coordinator to confirm): `.claude/scratch/pm/bothost_side/BotHost.exe` is 13,524,992 bytes,
   the same as `bin/bot_host/Debug/BotHost.exe` (19:53), and holds the `#ifndef NDEBUG` fault-injection text. Debug is
   `/Od`, `/MTd`, `_DEBUG` (`sources/bot_host/BotHost.vcxproj:81-83`). The only Release BotHost is from 14:07, so the 18:13 run was almost surely Debug too.
2. **72% of the over-budget ticks come from 23 of 138 windows** (measured) in which the whole distribution shifts
   (mean 15.7 ms against 8.8 ms) while the bots log the same work (correlation of over-tick share with every message
   count tested about 0). The cause is most likely other load on the machine (builds, digests, clients); unverified.
3. Calm windows: 2.1% of ticks over, mean 8.8 ms per tick at 200 bots (about 44 us per bot), median window max 123 ms
   (measured). What fills those 8.8 ms cannot be split from the log; per-phase timers are step 1.
4. Threading is feasible: per-bot state is per-agent; a short list of shared objects needs a per-shard copy, a lock
   or a move to the main thread (see the design sidecar).

## Sidecars

- `hh-0750-bot-loop-threads/measurements.md` - the log analysis, burst timeline, log volume, A* and save costs; read
  to check a number or redo a measurement.
- `hh-0750-bot-loop-threads/quick-wins.md` - ranked quick wins with cost, fix, gain, risk and files; read before
  dispatching the quick-win work.
- `hh-0750-bot-loop-threads/threading-design.md` - shared-state audit, shard design, sync points, bots.json key,
  build steps with a Perf check each; read before the worker-thread work.

Note: `*.md` is gitignored here; these files need `git add -f` when committed.
