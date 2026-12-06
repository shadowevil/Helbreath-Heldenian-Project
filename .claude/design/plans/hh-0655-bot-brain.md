# HH-0655: the bot brain (level 1-180 progression)

*Design plan, Opus design agent 2026-12-06, saved by the coordinator. Rulings: d-149, d-155, d-156, d-159, d-163, d-164, d-165, plus "Don't forget item obtaining from mob kills". Research: `.claude/scratch/researcher/hh0655/progression.md` (P), `hh0654/report.md` (R4), `hh0653/report.md` (R3). Correction by the coordinator: level-up gold is 100/300 up to level 20 (d-161, HH-0659), not 100000.*

Findings that shaped it: `world_view` discards ground items from the map-data block (`bot_world_view.cpp:91-95`) and the host ignores the drop `EventCommon` (`entity_manager.cpp:2818`); creation stats are random (`bot_session.cpp:256`) though stats cannot be reset; nothing isolates a bot's exception from the host.

## 1. Architecture

`choose_task()` (`bot_tasks.cpp:94`) returns `wander_task` today; the brain plugs in there, keeping the task interface.

| File | Contents |
|---|---|
| `bot_character.h/.cpp` | `struct bot_character`: level, exp, stat pool, six stats, HP/MP/SP + maxima, hunger, gold, side/location, combat-mode flag, `std::array<item_slot,50> bag`, equipped slots, bank list, known spells, skill mastery. `character_parser::apply(code, data, size)`. Owned by `bot_session`, read via `session.character()`. |
| `bot_game_data.h/.cpp` | Read-only tables loaded once, shared as `const game_data&` (section 2). |
| `bot_knowledge.h/.cpp` | `personality`, `spot_stats`, `monster_stats`, `death_record`; load/save `game/server/bots/brains/<account>.json`. |
| `bot_planner.h/.cpp` | Pure functions: `plan_choice plan_next(const planner_input&)`, `stat_allocation next_stats(...)`, `target_score score_target(...)`, `keep_verdict judge_item(...)`. |
| `bot_brain.h/.cpp` | `class bot_brain` per `bot_agent`: knowledge, calls the planner, builds tasks. |
| `bot_tasks_hunt.cpp`, `bot_tasks_town.cpp` | `hunt_task`, `errand_task` (sell, bank, buy, equip), `civil_right_task`, `study_task`, `rest_task`. |
| `bot_brain_check.cpp` | `--brain-check` mode (section 7). |

Wiring: `bot_agent` gains `std::unique_ptr<bot_brain> brain`; `task_context` gains `bot_brain& brain`, `const game_data& data`; `choose_task(ctx)` returns `ctx.brain.next_task(ctx)`; `bot_session::on_game_packet` feeds every message below to `character_parser` first.

Messages parsed: PlayerCharacterContents 0x0FA40000, PlayerItemListContents 0x0FA314DD, ItemPosList 0x0B5B, ResponseInitData 0x05080405; notifies Hp 0x0B07, Mp 0x0B14, Sp 0x0B15, Exp 0x0B0A, LevelUp 0x0B16, LevelUpPoints 0x0BFA, SettingSuccess/Failed 0x0BB3/0x0BB4, Skill 0x0B23, Hunger 0x0B39, MagicStudySuccess/Fail 0x0B10/0x0B11, Killed 0x0B09, TravelerLimitedLevel 0x0B38; items ItemObtained 0x0B01, ItemObtainedBulk 0x0BF8, ItemPurchased 0x0B06, set_item_count 0x0B25, ItemDepletedEraseItem 0x0B20, ItemSold 0x0B31, ItemToBank 0x0B19, CannotCarryMoreItem 0x0B05, NotEnoughGold 0x0B08; ResponseCivilRight 0x0FC9420F, ResponseRetrieveItem 0x0DF30752.

One motion channel: attack (CommandMotion 3), precast (4), GetItem (5) share the navigator's seq, pending request and bad_origin adoption as `navigator::attack(target_id, tx, ty)`, `navigator::precast(magic_type)`, `navigator::pick_up()`. Non-motion requests (use item, cast release 0x0A0D, shop, bank, party) go through `session.send_command()`.

Planner: hard-rule stack, then utility scoring.
1. Dead: wait (session restarts).
2. Leaving: `logout_task`.
3. Traveller level 5-19, side 0: `civil_right_task` (exp pins at level 20).
4. On a map whose level band excludes the bot: travel out.
Danger interrupts live in `hunt_task`. Stat spending happens on any out-of-combat tick with pool > 0.

| Goal | Score inputs |
|---|---|
| `hunt(spot)` | expected exp/hour (learned, else prior) x readiness (potions, bag, HP) - travel time - danger x caution + exploration bonus |
| `errand` | bag fill^2, potions below the personality minimum, an affordable upgrade |
| `learn_spell` | next useful spell's INT met and gold available (mage) |
| `rest` | low HP/MP without potions, hunger < 30 |
| `idle_social` | sociability x time since last idle, town only |
| `end_session` | time online / session length (population leave path) |

Hysteresis: switch only when the task finishes or a new score beats the current by 25%. Explainability: one log line per decision, e.g. `bot-000012 plan: hunt(elvfarm:field) 0.71 | errand 0.38 | rest 0.05 (exp/h 4.1k, n=6)`.

Improving gradually (d-164), per bot, persisted: `spot_stats {map, cell, seconds, kills, exp, deaths, damage_taken, potions_used}` as EMAs with an exp/hour prior from the spawn mix (npc_configs exp mean / hp x level multiplier 1.025+0.025*(80-L)) and exploration bonus `c*sqrt(ln N / n)` (c = curiosity); `monster_stats {config_id: damage per hit, swings to kill, exp seen}` (replaces untraced formulas); `death_record {map, cell, killer, level, play-seconds}`, danger decaying over ~3 h play. Brain file written at logout and every 5 min (temp + rename), versioned, a few KB; missing/corrupt starts from priors.

## 2. Data

Loaded read-only: `formulas/level.json`, server.json `character.*`; world.db `maps`, `map_spot_mob_generators`, `map_npcs`, `map_teleport_locations`, `npc_configs`, `items`, `shop_items`, `npc_shop_mapping`, `magic_configs`, `skill_configs`, `potion_configs`, `teleport_destinations`. Hard-coded: random generator mixes (`entity_manager.cpp:2991-3540`) as a `random_mix` table; boss blacklist (34, 38, 39, 48); build plans and spell ladder; hunting-spot catalogue generated from spawn tables plus a coded override list (avoid arefarm stone golems below level 6); shop/bank/tower maps and NPC ids (56, 62, 58, 57, 63). `world_data::load` grows into `game_data::load`; a missing table fails start-up with a log line.

## 3. Combat loop (`hunt_task`)

- Targets from `world_view`, which keeps NPC `config_id` and ground items. Score `exp_mid / est_seconds_to_kill x (1 - risk)`, `risk = est_hits_taken x max_dmg / hp_now`, weighted by caution. Skip bosses; anything adjacent to or damaged by a real player in the last 5 s (courtesy, d-159); targets not reachable within radius 15.
- Engage: walk adjacent, swing attack_type 1 no faster than 624 ms + 40-250 ms jitter; re-approach when it moves.
- Combat mode tracked locally (ToggleCombatMode 0x0A0B; initial state from init appearance, unverified); on before fights, off in town (blocks party/trade).
- Thresholds from caution: potion at HP 40-60%; flee below 25-35% without potions then recall (scroll 114 / spell 12) 10 s after last damage; mana potion below 30% (mage); food at hunger <= 25.
- Loot: credit kills on dying op 9 for its own target; drops from EventCommon 0x0FA314DB ItemDrop/SetItem and map-block 0x04. Pick up its own kill's tile within ~20 s (walk on, GetItem); never take another player's kill drop or an item a player within 3 tiles is heading to. `judge_item`: gold always; potions/food to stack targets; usable gear that beats what it wears; sellables by price per weight; rest left. CannotCarryMoreItem raises the errand score.
- Upgrades are limited by gold (100/300 per level-up, kill loot, sales), STR (`ceil(weight/1000)`), level and armour stat requirements, weapon skill.
- `request_stop` ends the hunt after the current kill; deep maps recall or walk home within `logout.task_timeout_seconds`.

## 4. Builds and personality

Seeded from `hash(account_number, brain.seed)` (not the per-run RNG), so an account keeps its build. Creation (`bot_session.cpp:256`) spends points by build; existing characters infer it (INT+MAG > STR+DEX = mage).
- Warrior: STR to each next weapon (14 long sword, 28 broad sword, 40 claymore, 52 great sword), DEX for weapon skill, VIT; fill 4:3:3 STR:DEX:VIT, CHR 10.
- Mage: INT to each next spell (18, 20, 24, 26, 34, 47, 67, 123), MAG for mana, a little VIT, STR 15 for the wand.
- Spend via LevelUpSettings 0x11A01000 (18 bytes); wait for SettingSuccess before the next.
Personality: build (warrior 60 / mage 40 default), caution, sociability, chattiness, greed, curiosity, session minutes, pause scale; ranges in bots.json.

## 5. Social (minimal, safe)

- Party: invite (0x0A32) a same-side bot or player on the same spot by sociability; accept QueryJoinParty 0x0B81 with 0x0A30 out of combat mode; leave (0x0A33) on spot change; one invite per target per 10 min.
- Trade: never opens; accepts player-opened trades only to receive (confirm with offer_revision when giving nothing, else cancel 0x0A21); <= 3 per 10 s.
- Chat: sparse local lines (0x03203204) from `bot-chat.json`, about once per 10-30 min scaled by chattiness; whispers/local lines naming the bot get a canned reply after a human-like delay; never shout.
- Fighting players: open question Q1.

## 6. Shipped-feature concerns (d-165)

bots.json `brain` section: `seed`, `builds {warrior, mage}`, personality ranges, `knowledge_dir` ("brains"), `avoid_maps`, `party.enabled`, `trade.enabled`, `chat.enabled`/`chat.file`, `decision_log`. Every key defaults. The existing `behaviours` array becomes personality priors (trader/shopper/banker more town time, idler more idle, party_hunter higher sociability; `maps` an allow-list, `level_min/max` a band filter; `crusader` accepted and ignored until a crusade ticket).
CPU: planner only on task end or a staggered 3 s re-score; target scoring O(entities in view) every 500 ms; chase replanning rate-limited on the shared path_finder. Goal < 1 core and < 300 MB for 200 bots (HH-0657 measures).
Failure isolation: try/catch in `bot_population::update_agent`; a throw logs account/task/phase, writes an HH-0656 report candidate, drops the task, 60 s wander; a third throw in an hour logs that bot out. Impossible states are report candidates, not asserts.
Logging: decisions at info; per-swing/per-step on debug; per-bot summary every 10 min; `logs/progress_<start>.csv` every 10 min per bot (level, exp, exp/h, spot, deaths, gold, build).

## 7. Testing at real rates

- A fresh bot reaches level 5 in about 15-25 min on default/farms (534 exp at 3x), proving B1-B4 in short runs.
- Levels persist; every run (and HH-0657's) levels the same accounts further, so later tickets are shown on characters earned by play.
- `--brain-check` runs the pure planner on synthetic `planner_input` states against the real `game_data` (no server, nothing faked): level 4 traveller -> hunt default field; level 5 NONE on default -> travel home then civil right; level 35 warrior STR 40 -> huntzone3/4 or aresdend1, claymore; level 60 mage INT 47 -> learn lightning; level 120 -> middleland/dglv4, never an excluded band; HP 20% no potions -> flee and recall; a death_record spot -> avoided; all 180 levels -> chosen spot reachable via `find_map_route`. Exits 0/1, runs every build.
- 134.7M exp to 180 is weeks of play; logic above ~40 is covered by `--brain-check` until the fleet gets there.

## 8. Sub-tickets (in order)

HH-0660 (organic movement) slots after B2; the hunt's approach walks use its leg walker.
- **B1 Character model, brain skeleton, isolation:** `bot_character` + parser, `game_data`, `bot_knowledge` + save file, personality seeding and build-aware creation, `bot_brain` with wander/logout only, try/catch isolation, decision lines, `--brain-check` stubs, progress CSV. Done when a live bot's character summary (level, stats, gold, bag) matches the client (hb_get_state), its brain file survives a relog, and an injected exception (debug build) leaves the other bots running.
- **B2 Melee hunting and loot, levels 1-5:** navigator attack/pick_up, combat-mode tracking, config_id and ground items in world_view, target scoring, courtesy, `judge_item`, `hunt_task` on default/farms (stone-golem area avoided). Verify the `PacketEventGroundItem` layout first. Done when a fresh bot kills rabbits/slimes, picks up its own drops, reaches level 3+, 0 timing kicks, no pickup of a player's drop.
- **B3 Stat spending and citizenship:** stat plans, LevelUpSettings, `civil_right_task` (home town or cityhall; never on default). Done when a bot reaching level 5 joins its home town, its points match its build plan, both survive a relog.
- **B4 Survival:** potion/food/flee/recall thresholds, `rest_task`, death memory and danger penalties, hurt-logout avoidance. Done when a bot facing a too-strong monster drinks, flees and recalls, and after a death its brain file holds it and the next pick avoids that cell.
- **B5 Town errands and gear:** shop list/buy/sell (0x0FA31500, 0x0A04, 0x0A13/0x0A15), bank (0x0A05, 0x0DF30751), equip_item 0x0A02 with requirement checks, full bag triggers a return. Verify the weapon-skill manual behaviour first. Done when a full-bag bot sells, banks surplus, buys potions and a better weapon, equips it, returns to hunt.
- **B6 Magic:** `study_task` at wzdtwr_1/2 (0x0A0E), precast then cast (0x0A0D, <= 1/s), mage loop and mana thresholds. Done when a mage-build bot learns magic missile and kills with it, no dropped casts.
- **B7 Travel and spot learning:** spot catalogue, exp/hour/danger/curiosity loop, door chains, William teleporter (verify its tail), level-band exits, deep-map leave path within drain limits. Done when the progress CSV shows fleet bots moving from farms to aresdend1/elvined1 or huntzones as they level, per-spot exp/h rising over sessions.
- **B8 Party, trade, chat:** section 5. Done when a real player (tester) is invited by a bot, can trade an item to it, gets a natural chat reply; bots party on a shared spot.
- **B9 Brain tuning and budget:** personality ranges, hysteresis, CPU and log volume in a 50-bot run, hoster docs for the `brain` keys (feeds HH-0661). Done when 50 bots run 2 h under budget with varied spots and pacing and no robotic patterns in a side-by-side review.
Deferred: crusade/Heldenian duties, quests, mining/fishing, hunter mode (own tickets later).

## 9. Risks

Untraced hit/damage formulas (learned monster_stats cover it); skills at 0 never train and manuals are a guess (verify in B5); arefarm stone golems; force-recall outside a band; few maps above level 100 (crowding); deployed world.db vs seed; a courtesy bug reads as a loot thief.

## Questions for the user

- Q1: may a bot ever start a fight with a real player (d-155)? Recommended: fight back only when attacked, never start a PK.
- Q2: where do chat lines come from? Recommended: an editable `bot-chat.json`, English only, canned replies, no generated text.
