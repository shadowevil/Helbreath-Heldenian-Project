# decisions (index)

*Assessed 2026-11-23 (docs standard sect. 1) and split the same day (HH-0025): the file was 15 KB, over the 10 KB goal (d-026). Entries are grouped by topic into six sidecars of 2-3.5 KB, so a lookup is this index plus one sidecar. Read this when you are about to change something that one of these rulings settles, or when asked "why is it like this".*

**Add a decision:** append the `## d-NNN Title` entry (date, exact quote, decided, recorded in) to the sidecar of its topic, then add one line here.

**Scope (user, 2026-11-23): "the decisions pipeline is strictly for set-in-stone decisions that have been made. Nothing else."** An entry is a settled decision the user made, in the user's own words. No proposals, assumed defaults, open questions, pending or deferred work, measurements, status, history of how a decision was reached, or choices an agent made unasked. No exact quote, no entry. Where the rule itself lives is the "Recorded in" line; this file never restates it.

Entry format: date, the user's exact quote, what was decided, where it is enforced or recorded.

Sidecars are under `.claude/docs/decisions/`. Each line: id, title - scope; sidecar; WHEN to read it.

## Versioning, build proof and databases (`decisions/versioning-and-database.md`)
- d-001 SDL versioning and a SQL source directory - Helbreath-SDL's versioning adopted in full; `sources/database/` is the source of truth. Read before version or database work.
- d-002 Clock-skew window exchange stays - the build proof keeps it. Read before touching the login proof.
- d-008 Old versioning files removed - the INI system and build counters are gone. Read before reintroducing a counter or INI.
- d-017 Operator-state tables preserved - `admins`, `banned_list`, `admin_command_permissions` rows carry over rebuilds. Read before changing `build_databases.py`. (Note 2026-11-27, HH-0149: the generator and `OPERATOR_TABLES` are gone; the tables live in `player.db`, d-044.)
- d-018 Build tools may run read-only git - the Build ID generator. Read before adding git calls to a build tool.
- d-019 Clock-skew retry - skew-refused login gets the server window and retries once. Read before changing login retry.
- d-020 Game-port gate bypass closed - versioned enter-game, same address and password. Read before changing the game-port gate.

## Build layout, deploy and generated files (`decisions/build-layout.md`)
- d-003 Layout: sources, bin, build, staged, game - what each folder holds; deploy assembles `game/`. Read before moving or writing build output.
- d-004 Static files change only in `staged/` - read before editing anything under `game/`.
- d-005 Client configs generated and persist - deploy never overwrites them. Read before changing deploy or client settings.
- d-006 Server configs generated with defaults and persist - same for `server_config.json`, `gameconfigs/`. Read before changing deploy or server config.
- d-007 Solution file at the repo root - `Helbreath.sln` location. Read before moving project files.

## Naming and the Phase R rename (`decisions/naming-and-phase-r.md`)
- d-009 Files and folders are snake_case - read before naming or renaming files.
- d-010 Phase R through a dry-run and a review - scripts are dry-run and reviewed first. Read before a bulk script.
- d-013 W7 is a global hook - the naming check. Read before changing hook enforcement of naming.
- d-021 Phase R naming choices - acronyms, interface `I`, deferred data, kept names. Read before renaming a file or type.

## Docs standard and CLAUDE.md size (`decisions/docs-and-claude-md.md`)
- d-011 Docs follow the global docs standard - lowercase-hyphenated, lean indexes plus sidecars. Read before adding or restructuring a doc.
- d-012 Tools location is each project's call - `.claude/tools/`, no hook. Read before placing a new tool.
- d-016 CLAUDE.md stays lean - short rule plus pointer. Read before growing CLAUDE.md.
- d-026 Docs linked from CLAUDE.md stay under 10 KB - audit, then split or keep with a dated reason. Read before a doc nears 10 KB.

## Git, tickets and how agents work (`decisions/git-tickets-workflow.md`)
- d-014 Git follows the global rules - the project's no-git rule is gone. Read before running git.
- d-015 Original-Helbreath is the source of truth - read before guessing at original behaviour, protocol or data.
- d-022 Commit to Development only; no push until told - read before any push.
- d-023 Adopt the ticket system - prefix, board, CLI location. Read before touching ticket configuration.
- d-025 Small tickets as tasks and sub-tasks - in_progress rules, comments, the user views only. Read before filing or moving a ticket.
- d-030 Finish the tickets; park in `user_review` only what screenshots or agents cannot verify - read before stopping work to wait on the user.
- d-051 Only the coordinator runs servers, one at a time; agents run clients only. Read before any brief or test that needs a server.

## World/screen rendering and the client agent MCP (`decisions/world-screen-and-mcp.md`)
- d-024 World and screen space drawn separately - 800x600 world upscaled; UI native-res and uniform. Read before changing rendering or UI scale.
- d-027 MCP bridge uses SDL's debug guards - `DEF_CLAUDE_TESTING` derived from `_DEBUG`. Read before touching the bridge build guard.
- d-028 MCP ports, location, server commands - 8891-8898, `.claude/tools/agent_mcp/`, server commands deferred. Read before changing the bridge.
- d-029 Full-width dims and bars cover the whole window in stretch - read before changing stretch-mode UI fills.
- d-031 Test accounts and characters without asking - create as needed on the local server, track and reuse them. Read before an in-game test.
- d-032 The minimap uses SDL's three-tier pyramid - levels 01-03 as JPG q92, no 2k level, hidden on maps without art. Read before changing the minimap or its images.
- d-033 Two-tier minimap; the top tier becomes the parchment map view - supersedes d-032's three tiers. Read before changing the minimap or the parchment view.
- d-067 The server tracks what each client knows (SDL known sets) for entities, ground items, map objects and dynamic objects; no client full-object requests. Read before changing what the server streams to a client.

## UI look (`decisions/ui-look.md`)
- d-034 Text uses the classic drop shadow, rarely an outline - black copy +1 px right and down. Read before styling recreated text.
- d-035 An HD counterpart replaces the lower-quality version - draw HD at every scale, archive the old art. Read before adding or keeping a low-resolution asset that has an HD version.
- d-036 No fallbacks to old versions; fallbacks only at the user's discretion. Read before keeping an old path or asset beside its replacement.
- d-037 Every inset uses the standard kit inset; only a nested inset may get another shade, asked first. Read before drawing a recessed panel in a dialog.
- d-039 No bitmap fonts: every font is a TTF; AvQest is cleared to ship. Read before adding or keeping any text drawn from a sprite sheet.
- d-046 Unified dialog text styles: light text with the black drop shadow, red headings kept, inset unchanged. Read before colouring or styling any dialog text.
- d-047 VSync on by default; the frame cap is the fallback. Read before changing display defaults.
- d-048 Black Chancery (Bitmap1) text keeps its 3.82 colouring, an exception to d-046 (which covers the default font). Read before styling Bitmap1 text.
- d-050 UI text uses regular Tahoma with the kit's 0.5 px faux bold (the Character Info look; the bold face was too heavy), never scaled as an image: rasterised at output size with the font size fitted to the same space at every resolution; no nearest-neighbour filtering on any UI or screen scaling. Read before changing fonts, text rendering or any scaling filter.
- d-064 The login panel fades in 100 ms after the screen switch (was 500 ms). Read before changing screen or panel fade timing.

## Action system and time (`decisions/action-system.md`)
- d-040 Action/reaction overhaul keeps today's feel and frame timings, takes SDL's structure, adopts the 100 ms post-action hold. Read before changing actions, combat timing or the action plan.
- d-041 Server time sync like SDL's; the General tab shows date, time and server time with seconds. Read before changing time sync or that tab.
- d-042 Player and entity animations rebuilt as a structured, smooth, tweakable system. Read before changing animation tables, `set_owner` animation or entity motion.
- d-043 SDL entity framework on SQLite; databases gamedata / player / world; server config in JSON. Read before database, schema or config work.
- d-044 Database migration rulings: models define structure, ensure may alter, operator tables to player, JSON template + local override, table homes, sql_release bump at player cutover. Read before database, config or log-storage work.
- d-049 Cut over completely: no compile switches or parallel old/new paths once the new one is verified. Read before planning any migration.
- d-045 Schemata is an external library, vendored unedited in sources/dependencies/external/schemata/ (refresh.md pins the commit); never referenced from the local checkout. Read before wiring or refreshing Schemata.
- d-052 NPC frame times follow what the Original-Helbreath client sources agree on (narrows d-040 for NPCs). Read before changing NPC animation timings.
- d-053 Animation frames are skipped only to catch up with real time after a stall. Read before changing the animator's update loop.
- d-061 NPC frame times match the official 2.20 client (narrows d-052). Read before changing NPC animation timings.
- d-062 Movement must be as smooth as possible at every frame rate, vsync on or off (HH-0140 acceptance). Read before changing frame pacing, interpolation or the frame limiter.

## Graphics protocol (`decisions/graphics-protocol.md`)
- d-038 Display capabilities (real refresh rate, window modes, mode lists) are specified in the graphics protocol and implemented by every backend, never called on SFML directly. Read before adding a display or window feature.
- d-063 Map tile drawing is batched through the graphics protocol to under 1 ms a frame (measured). Read before changing how tiles or other bulk sprites are drawn.
- d-066 The camera moves by sub-pixels; smooth motion is kept over crispness while moving (sharp at rest). Read before snapping or rounding the camera or world composite offset.

## Gameplay scope against 3.82 (`decisions/gameplay-scope.md`)
- d-054 The 3.82 chat commands the server never registered (/join, /fi, /setpf, /pf, /rep+, /rep-, /hold, /free, /tgt, manual Heldenian start) stay out. Read before restoring a 3.82 chat command.
- d-055 Baseline is the official 2.20 sources; where the 3.82 bundle updates a 2.20 mechanism use 3.82, where it adds a whole new feature the user evaluates first (refines d-015). Read before porting any original formula or rule.
- d-056 Haste is not an original spell and is removed (spell, status and timing term). Read before adding a speed-up status or spell.
- d-057 The Ice GBH (item 766) is not an original item; not added. Read before adding a freeze weapon.
- d-058 Activated weapon abilities work on players only, as in 2.20. Read before changing weapon special abilities.
- d-059 Monsters casting the ice line spell (Blizzard) pay the mana and deal its damage (3.82 port). Read before changing NPC magic.
- d-060 No elemental damage system; one general magic resist, poison and freeze only. Read before adding any element damage or resist.
- d-065 Observer mode is removed until it is rebuilt properly as its own feature. Read before adding any spectator or observer camera.
- d-068 The 3.82 NPC content (war units 82-89, spawn entries 34-61, invasion mobs) stays; its lookups are fixed. Read before removing 3.82 NPC content.
- d-069 Bugs present in 2.20 too are fixed in our code, not kept as original behaviour. Read before keeping a 2.20 quirk.
- d-070 A summoned God's Hand Knight takes the summoner's side. Read before changing war-unit sides.
