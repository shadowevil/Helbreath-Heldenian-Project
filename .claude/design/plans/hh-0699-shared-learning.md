# HH-0699 shared learning (d-186) - plan

Written by the Opus design agent, 2026-12-07. Verified (V) in code 2026-12-07; everything else is a design choice (D).

## Facts (V)
- One thread: `bot_population` runs every bot on the main thread (`run_wave` loop, `main.cpp`). `thought_server`'s thread reads only `thoughts()`. So the pool is main-thread only, with no locks (like `spot_catalogue` and `invite_board`).
- Brain: `bot_knowledge::save` writes the whole file to `.tmp` and renames it; a bad file goes to `.corrupt-<unix>` and `report_candidate` is called. `knowledge_dir` = `game/server/bots/brains`.
- Death memory fades over each bot's `play_seconds` (`death_weight`, `bot_survival.cpp`); `danger_factor` cuts a score 20-40x per fresh death; the spot slip excludes any `death_factor < 1` (`bot_brain.cpp` `make_hunt`).
- `find_map_route`: a Dijkstra over maps with whole-number costs (`door_cost` 1, `monster_map_cost` 10, constants in code); destinations are deduplicated, and the navigator picks the nearest door tile itself (`go_through_door`). So "per door" means per map->map edge.
- `wits::slips` draws only when chance > 0, and the chance is exactly 0 at intelligence 1.
- `main.cpp` has no lock against two hosts sharing one bots folder.

## 1 Data model (D) - `shared_pool`, new `bot_shared.h/.cpp`
One pool per faction: faction = `side()` when a citizen, else `home_town` (`town_of`). Records:
- `spot_lore` {spot key, band, build, seconds, exp, kills, deaths, flights, bad_ends, clock, reporters[<= max_reporters]{bot, seconds, exp, bad_ends, clock}, others{...}}. band = level / `level_band_width`. When the reporter list is full, the oldest folds into others.
- `death_lore` {map, x, y, killer_config, band, clock, bot}
- `hazard_lore` {map, tile, config_id, true radius, clock, bot}
- `box_in_lore` {map, tile, spot key, clock, bot}
- `leg_lore` {from, dest | "william:<hall>><dest>", mean_seconds (EWMA over `leg_window_samples`), samples, deaths, failures, clock}
- Live only, never saved: occupancy, a map from spot key to the set of account numbers hunting there now.

Fading: every weight is exp(-age / memory) with age measured on `pool_clock`, the seconds the host has run, saved in the file. Downtime does not fade anything. Records under `min_weight` are pruned at save. Caps per faction: `max_spot_records` 3000, `max_deaths` 2000, `max_hazards` 500, `max_box_ins` 500, `max_legs` 2000; the lowest weight goes first. Worst-case file is about 1.5 MB; typical is under 200 KB.

## 2 Write path (D; hooks V)
- `bot_brain::note_spot_visit` -> `pool.add_visit` (seconds, exp, kills, deaths, bad_end).
- `book_route_flee` and an escape's bad_end -> flights += 1.
- `record_death` -> `pool.add_death` (+ `charge_death` -> spot deaths).
- `note_box_in`, after `charge_bad_end` -> `pool.add_box_in` (+ spot bad_ends).
- `update_hazards`, the new-read branch only (where the "sees ..." thought fires) -> `pool.add_hazard` with the true radius, not `judged`.
- `route_walker::update`: time a leg from `go_through_door` to `nav.map_name() == route->front()`; a death mid-leg -> deaths += 1 (no time); a failed door -> `failed_leg_seconds`; a leg > `max_leg_seconds` is dropped. `william_task`'s arrival -> a William leg.
- `make_hunt` pick -> `pool.occupy(spot, bot)`; `note_spot_visit`, abandon and `on_logout` -> vacate.

Plumbing: `bot_population` owns `shared_store` (one pool per faction) and gives each `bot_brain` a pointer; tasks reach it through `context.brain`.

## 3 Read path (D) - pure functions in `bot_shared.cpp`, passed to `rank_spots` through `travel_input.shared`
- `shared_view(spot)` sums the records of the bot's band (weight 1) and the bands either side (`neighbour_band_weight`), for its build, minus the bot's own reporter entry (so nothing is counted twice).
- support = min(1, distinct reporters / `min_support`).
- Exp trust t = `shared_weight` * support * (1 - curiosity * `curiosity_discount`); effective shared seconds S = min(seconds * t, `max_shared_seconds`).
- New prior = (prior * P + shared_exp_rate * S) / (P + S), with P = `prior_weight_seconds`; then `blended_exp_per_hour` with the bot's own record, as now. Own time keeps adding, so its own experience overtakes shared data.
- Danger trust d = `caution_danger_base` + caution * `caution_danger_weight`. shared_factor = 1 / (1 + `shared_death_scale` * d * sum(shared death weights near the spot)) * (1 - `hazard_spot_factor` * fresh hazards near it). Shared bad ends join own bad ends at d * `shared_bad_end_weight`. `death_factor` stays own-only, so a slip's exclusion rule is unchanged.
- crowd = 1 / (1 + `crowd_weight` * max(0, others there - `crowd_free`)).
- score *= shared_factor * crowd. A new field `rank.shared_effect` = score / own-only score.

## 4 Intelligence (D)
In `make_hunt`, one extra `wit.slips(random)` per choice. Only on a slip, n = `wit.count(random, 4)` and the n kinds are drawn:
- wrong_band: reads a band `wit.grow(1, 4)` bands away;
- lucky_report: support = 1;
- warning_ignored: d = 0 and hazards ignored;
- crowd_follow: crowd turned into a bonus 1 + `crowd_weight` * others.

Each mistake is noted with `wit.note(..., "shared", ...)`. At 1.0: chance = 0, `slips()` draws nothing, `count()` is never called, and the read path uses no randomness. No new draws (no new per-aspect keys, d-182).

## 5 Route costs (D)
`find_map_route` and `map_route_cost` gain an optional cost provider: `edge_cost(from, dest, static)`. Learned = mean_seconds / `leg_seconds_per_cost` + deaths * `leg_death_cost`. Cost = round((static * `leg_prior_samples` + learned * n) / (`leg_prior_samples` + n)), with n = samples * fade. With no sample the provider returns static unchanged (today's `step_cost`), so door units and `door_penalty` / `william_min_saving` keep their meaning. Fresh hazard sightings on a map add `hazard_map_cost` when the bot passes through it. `rank_spots` (`reach_of`), `route_walker::update` and `william_route` take the same provider.

## 6 Persistence (D)
- Files: `<config>/<shared.dir>/<faction>.json` (default `game/server/bots/shared/aresden.json` and `elvine.json`), beside `brains/`.
- Contents: {version, faction, saved_at_unix, pool_clock, spots, deaths, hazards, box_ins, legs}, written compact.
- Load in the `bot_population` constructor. Save when dirty every `save_seconds`, and once after the drain (`run_wave` end). Same `.tmp` + rename as the brain file.
- A bad file or another version -> `.corrupt-<unix>`, `report_candidate`, start empty.
- `--once` neither loads nor saves.
- Contention: a `<faction>.json.lock` file holding the pid and start time. A live lock -> the second host runs with the pool read-only and logs a warning.

## 7 Thoughts (existing kinds, prefixed "shared:", so no enum or table change)
- spot: "shared: spot X 41k/h from 5 bots (band 3, warrior), own 0.3 h; trust 0.42, effect x1.35"
- spot: "shared: avoids X: 2 deaths, 1 hazard reported by others (x0.31)"
- hazard: "shared: <unit> seen at map (x,y) 4 min ago by another bot; route cost +N"
- plan: "shared: route to X via Y, learned 85 s over 12 legs against static 3"
- mistake: wrong band / lucky report / warning ignored / follows crowd (`wit.note`)
- The `think_choice` hint names `shared_effect` when it is far from 1 (more than `note_share` away).

## 8 bots.json section "shared" (`for_each_shared_key`)
| key | default | range |
|---|---|---|
| enabled | true | bool |
| dir | "shared" | path |
| save_seconds | 120 | 10..3600 |
| level_band_width | 10 | 1..50 |
| neighbour_band_weight | 0.5 | 0..1 |
| spot_memory_hours | 6 | 0.1..240 |
| danger_memory_hours | 3 | 0.1..240 |
| hazard_memory_minutes | 20 | 1..1440 |
| box_in_memory_hours | 6 | 0.1..240 |
| leg_memory_hours | 24 | 0.1..720 |
| min_weight | 0.02 | 0..0.5 |
| max_reporters | 8 | 1..64 |
| shared_weight | 0.5 | 0..1 |
| max_shared_seconds | 3600 | 60..86400 |
| min_support | 3 | 1..50 |
| curiosity_discount | 0.6 | 0..1 |
| caution_danger_base | 0.5 | 0..1 |
| caution_danger_weight | 0.5 | 0..1 |
| shared_death_scale | 2.0 | 0..40 |
| shared_bad_end_weight | 0.5 | 0..1 |
| hazard_spot_factor | 0.3 | 0..1 |
| hazard_map_cost | 3 | 0..50 |
| crowd_weight | 0.25 | 0..5 |
| crowd_free | 1 | 0..20 |
| leg_seconds_per_cost | 30 | 1..600 |
| leg_prior_samples | 3 | 0..100 |
| leg_window_samples | 20 | 1..1000 |
| leg_death_cost | 5 | 0..100 |
| failed_leg_seconds | 300 | 0..3600 |
| max_leg_seconds | 1800 | 60..7200 |
| max_spot_records | 3000 | 100..100000 |
| max_deaths | 2000 | 10..100000 |
| max_hazards | 500 | 10..10000 |
| max_box_ins | 500 | 10..10000 |
| max_legs | 2000 | 10..100000 |
| note_share | 0.1 | 0..1 |

## 9 Phases (one editor each, in order)
- **P1 Store and file.** `bot_shared.h/.cpp` (new), `bot_config.h/.cpp`, `bot_population.h/.cpp`, `main.cpp`, `CMakeLists.txt`, `BotHost.vcxproj(.filters)`. Done when: the pool loads, saves, fades and caps; the corrupt and lock cases work; `--brain-check` cases pass. Live: a 4-bot 5-min run writes both faction files; kill the host and restart, and the counts survive.
- **P2 Writes.** `bot_brain.h/.cpp`, `bot_tasks_hunt.cpp` (occupancy), route walker. Thought lines. Done when: every event lands in its record. Live: 8 bots 15 min; the file shows visits, deaths and hazards from several bots.
- **P3 Spot reads, personality and intelligence.** `bot_spots.h/.cpp` (`travel_input.shared`, rank fields), `bot_brain.cpp` (`make_hunt`). Done when: brain-check shows own weighs over shared, the double-count exclusion, support, crowd, the four slips, and no draw at intelligence 1. Live: seed a death or hazard with one bot; other bots of the same faction rank the spot down before dying there (thought "shared: avoids").
- **P4 Route costs.** `bot_routes.h/.cpp`, `bot_tasks_town.cpp` (William leg), `bot_spots.cpp` (`reach_of`, `william_route`). Done when: no samples gives identical routes; samples change the edge cost. Live: one bot's slow leg changes another bot's route (thought "shared: route").
- **P5 A/B.** No code. Snapshot `shared/` and `brains/`. Run 16 bots, 20 min at intelligence [0,0]; restore the snapshot; run at [1,1]; then repeat with `shared.enabled` = false as a baseline. Done when: intelligence 0 shows more deaths and fewer kills.

## 10 Risks
- Herding: crowd penalty, curiosity discount, own-first blending, `pick_spot` stretch.
- Stale data: pool-clock fading, short hazard memory, own-first; delete the file after a world patch.
- One death closing a spot faction-wide: separate mild shared_factor; slips use only the own `death_factor`.
- Leg-time noise (AFK, rests, deaths): `max_leg_seconds`, EWMA, prior samples.
- File contention: lock file plus read-only fallback. Main thread only, so no races inside the process.
- Save stall: compact JSON, caps, every 120 s.
- A/B contamination: snapshot and restore between arms.
- Constants still in code (`death_memory_seconds`, `door_cost`, `monster_map_cost`) break d-167 today: a separate ticket.
- Per door-tile and per segment (entry->exit) costs are out of scope: the navigator picks door tiles itself.
