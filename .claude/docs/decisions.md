# decisions (index)

*Assessed 2026-11-23, split into sidecars (HH-0025), trimmed 2026-11-28 (HH-0259, d-026). Read before changing what a ruling settles, or when asked why.*

**Add a decision:** append the `## d-NNN Title` entry (date, exact quote, decided, recorded in) to its topic's sidecar, then one line here.

**Scope (user, 2026-11-23): "the decisions pipeline is strictly for set-in-stone decisions that have been made. Nothing else."** An entry is a settled user decision with the user's exact quote; no proposals, open questions, pending work, status, history or unasked agent choices. The rule lives in the "Recorded in" line, never here.

Sidecars are under `.claude/docs/decisions/`. Each line: id, ruling; "Before ..." is WHEN to read the sidecar.

## Versioning, build proof and databases (`versioning-and-database.md`)
- d-001 SDL versioning adopted in full; `sources/database/` is the source of truth. Before version or database work.
- d-002 Clock-skew window exchange stays. Before touching the login proof.
- d-008 Old versioning files removed. Before reintroducing a counter or INI.
- d-017 Operator-state tables preserved; now in `player.db` (d-044), generator gone. Before changing `build_databases.py`.
- d-018 Build tools may run read-only git. Before adding git calls to a build tool.
- d-019 Clock-skew retry: a skew-refused login gets the server window and retries once. Before changing login retry.
- d-020 Game-port gate bypass closed: versioned enter-game, same address and password. Before changing the game-port gate.

## Build layout, deploy and generated files (`build-layout.md`)
- d-003 Layout: sources, bin, build, staged, game. Before moving or writing build output.
- d-004 Static files change only in `staged/`. Before editing under `game/`.
- d-005 Client configs generated and persist; deploy never overwrites them. Before changing deploy or client settings.
- d-006 Server configs (`server_config.json`, `gameconfigs/`) generated and persist. Before changing deploy or server config.
- d-007 Solution file at the repo root. Before moving project files.

## Naming and the Phase R rename (`naming-and-phase-r.md`)
- d-009 Files and folders are snake_case. Before naming or renaming files.
- d-010 Phase R scripts are dry-run and reviewed first. Before a bulk script.
- d-013 W7 is a global hook (the naming check). Before changing naming enforcement.
- d-021 Phase R naming choices: acronyms, interface `I`, deferred data, kept names. Before renaming a file or type.

## Docs standard and CLAUDE.md size (`docs-and-claude-md.md`)
- d-011 Docs follow the global docs standard. Before adding or restructuring a doc.
- d-012 Tools location is each project's call: `.claude/tools/`, no hook. Before placing a new tool.
- d-016 CLAUDE.md stays lean. Before growing CLAUDE.md.
- d-026 Docs linked from CLAUDE.md stay under 10 KB; audit, split or keep with a dated reason. Before a doc nears 10 KB.

## Git, tickets and how agents work (`git-tickets-workflow.md`)
- d-014 Git follows the global rules; the project's no-git rule is gone. Before running git.
- d-015 Original-Helbreath is the source of truth. Before guessing at original behaviour, protocol or data.
- d-022 Commit to Development; no push until told. Before any push.
- d-023 Adopt the ticket system. Before touching ticket configuration.
- d-025 Small tickets as tasks and sub-tasks; in_progress rules, comments, the user views only. Before filing or moving a ticket.
- d-030 Finish the tickets; park in `user_review` only what screenshots or agents cannot verify. Before waiting on the user.
- d-051 Only the coordinator runs servers, one at a time; agents run clients only. Before any brief needing a server.

## World/screen rendering and the client agent MCP (`world-screen-and-mcp.md`)
- d-024 World and screen space drawn separately: 800x600 world upscaled; UI native-res and uniform. Before changing rendering or UI scale.
- d-027 MCP bridge uses SDL's debug guards. Before touching the bridge build guard.
- d-028 MCP ports 8891-8898, server commands deferred. Before changing the bridge.
- d-029 Full-width dims and bars cover the whole window in stretch. Before changing stretch-mode fills.
- d-031 Test accounts and characters without asking: create on the local server, track and reuse. Before an in-game test.
- d-032 Minimap three-tier pyramid, JPG q92, no 2k level, hidden without art (superseded by d-033). Before changing the minimap.
- d-033 Two-tier minimap; top tier becomes the parchment map view (supersedes d-032's three tiers). Before changing the minimap or parchment view.
- d-067 Server tracks what each client knows (SDL known sets); no client full-object requests. Before changing server streaming.

## UI look (`ui-look.md`)
- d-034 Text uses the classic drop shadow (black copy +1 px right and down), rarely an outline. Before styling recreated text.
- d-035 An HD counterpart replaces the lower-quality version: draw HD at every scale, archive the old art. Before keeping a low-res asset with an HD version.
- d-036 No fallbacks to old versions; fallbacks only at the user's discretion. Before keeping an old path beside its replacement.
- d-037 Every dialog inset uses the standard kit inset; only a nested inset may get another shade, asked first. Before drawing a recessed dialog panel.
- d-039 No bitmap fonts: every font is a TTF; AvQest cleared to ship. Before drawing text from a sprite sheet.
- d-046 Unified dialog text styles: light text with the black drop shadow, red headings kept, inset unchanged. Before colouring or styling dialog text.
- d-047 VSync on by default; the frame cap is the fallback. Before changing display defaults.
- d-048 Black Chancery (Bitmap1) text keeps its 3.82 colouring, an exception to d-046. Before styling Bitmap1 text.
- d-050 UI text: regular Tahoma with the kit's 0.5 px faux bold, rasterised at output size; no nearest-neighbour UI or screen scaling. Before changing fonts, text rendering or scaling.
- d-064 Login panel fades in 100 ms after the screen switch (was 500 ms). Before changing fade timing.

## Action system and time (`action-system.md`)
- d-040 Action overhaul keeps today's feel and frame timings, SDL structure, 100 ms post-action hold. Before changing actions or combat timing.
- d-041 Server time sync like SDL's; the General tab shows date, time and server time with seconds. Before changing time sync or that tab.
- d-042 Animations rebuilt as a smooth, tweakable system. Before changing animation tables or entity motion.
- d-043 SDL entity framework on SQLite; databases gamedata / player / world; server config in JSON. Before database, schema or config work.
- d-044 Database migration rulings (models define structure, operator tables in player.db, JSON template + local override). Before database or config work.
- d-049 Cut over completely: no compile switches or parallel old/new paths once the new one is verified. Before planning any migration.
- d-045 Schemata is vendored unedited in `sources/dependencies/external/schemata/`. Before wiring or refreshing Schemata.
- d-052 NPC frame times follow what the Original-Helbreath client sources agree on (narrows d-040 for NPCs). Before changing NPC animation timings.
- d-053 Animation frames are skipped only to catch up with real time after a stall. Before changing the animator's update loop.
- d-061 NPC frame times match official 2.20 (narrows d-052). Before changing NPC animation timings.
- d-062 Movement as smooth as possible at every frame rate, vsync on or off. Before changing frame pacing or the limiter.

## Graphics protocol (`graphics-protocol.md`)
- d-038 Display capabilities live in the graphics protocol and every backend, never called on SFML directly. Before adding a display or window feature.
- d-063 Map tile drawing batched through the graphics protocol to under 1 ms a frame (measured). Before changing tile or bulk sprite drawing.
- d-066 Camera moves by sub-pixels; smooth motion kept over crispness while moving (sharp at rest). Before snapping or rounding the camera or composite offset.

## Gameplay scope against 3.82 (`gameplay-scope.md`)
- d-054 The 3.82 chat commands the server never registered (incl. manual Heldenian start) stay out. Before restoring a 3.82 chat command.
- d-055 Baseline is official 2.20; 3.82 where it updates a 2.20 mechanism; a whole new 3.82 feature is evaluated by the user first. Before porting an original formula or rule.
- d-056 Haste is not an original spell and is removed. Before adding a speed-up status or spell.
- d-057 The Ice GBH (item 766) is not an original item; not added. Before adding a freeze weapon.
- d-058 Activated weapon abilities work on players only, as in 2.20. Before changing weapon special abilities.
- d-059 Monsters casting Blizzard pay the mana and deal its damage. Before changing NPC magic.
- d-060 No elemental damage system; one general magic resist, poison and freeze only. Before adding element damage or resist.
- d-065 Observer mode removed until it is rebuilt properly as its own feature. Before adding a spectator camera.
- d-068 The 3.82 NPC content (war units 82-89, spawn entries 34-61, invasion mobs) stays; its lookups are fixed. Before removing 3.82 NPC content.
- d-069 Bugs present in 2.20 too are fixed in our code, not kept as original behaviour. Before keeping a 2.20 quirk.
- d-070 A summoned God's Hand Knight takes the summoner's side. Before changing war-unit sides.
- d-071 Guild-dependent crusade duties (construct location, duty gate) wait for the guild rebuild. Before restoring commander or constructor.
- d-072 The 3.82 war units 82-89 stay unsummonable until given a cost. Before enabling a war-unit summon.

## Protocol and server authority (`protocol-authority.md`)
- d-073 Tester menu stays, behind one compile-time flag. Before gating or removing it.
- d-074 2.20 warehouse-bank and wizard-tower study checks restored. Before changing where bank or study work.
- d-075 Dead protocol ids are deleted. Before keeping an unused id.
- d-076 Item use at most once per 100 ms, too-early uses dropped silently. Before changing item-use pacing.
- d-077 Teleport list seeds the 2.20 and 3.82 entries. Before changing city-hall teleports.
- d-078 sql_release moves for the teleport table. Before HH-0280 database work.
