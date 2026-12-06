# decisions (index)

*Assessed 2026-11-23, split into sidecars (HH-0025), trimmed 2026-11-28 (HH-0259, d-026), re-split into one line per sidecar 2026-11-29 (HH-0295). Read before changing what a ruling settles, or when asked why.*

**Lookup:** find the d-id or topic below, open that sidecar; its Contents block holds one line per entry (ruling and WHEN to read it), then the full entries (date, exact quote, decided, recorded in).

**Add a decision:** append the `## d-NNN Title` entry (date, exact quote, decided, recorded in) to its topic's sidecar, add its line to that sidecar's Contents block, and add the id here. A decision that sets a coding rule must also be stated in the coding standards (`coding-standards.md` and its sidecars in `coding-standards/`), with its d-id cited there.

**Scope (user, 2026-11-23): "the decisions pipeline is strictly for set-in-stone decisions that have been made. Nothing else."** An entry is a settled user decision with the user's exact quote; no proposals, open questions, pending work, status, history or unasked agent choices. The rule lives in the "Recorded in" line, never here.

Sidecars are under `.claude/docs/decisions/`. Each line: path, ids, what it covers; read it before touching that area.

- `decisions/versioning-and-database.md` - d-001, d-002, d-008, d-017, d-018, d-019, d-020: Versioning, build proof and databases. SDL versioning, build proof, login clock-skew and game-port gate, operator-state tables. Before version, login-proof or `build_databases.py` work.
- `decisions/build-layout.md` - d-003, d-004, d-005, d-006, d-007, d-128: Build layout, deploy and generated files. sources/bin/build/staged/game layout, deploy, generated client and server configs. Before moving build output, editing under `game/` or changing deploy.
- `decisions/asset-layout.md` - d-141: the asset layout: master manifest, packs, names, archive. Before adding, moving or naming an asset.
- `decisions/naming-and-phase-r.md` - d-009, d-010, d-013, d-021, d-080, d-081, d-089, d-090, d-091, d-092, d-095: Naming, comments, strings, code layout and the Phase R rename. snake_case files, Phase R rename scripts and naming choices, W7 hook, comment style, wire-struct names. Before naming, renaming, bulk-scripting or writing comments.
- `decisions/docs-and-claude-md.md` - d-011, d-012, d-016, d-026: Docs standard and CLAUDE.md size. docs standard, tools location, CLAUDE.md and 10 KB doc limits. Before adding, splitting or growing a doc.
- `decisions/git-tickets-workflow.md` - d-014, d-015, d-022, d-023, d-025, d-030, d-051, d-130, d-144, d-145, d-147, d-148, d-149, d-150, d-151, d-152: Git, tickets and how agents work. git rules, Original-Helbreath source of truth, tickets, servers run by the coordinator only, batched client tests, server-side test bots. Before git, tickets or any brief needing a server or a client.
- `decisions/world-screen-and-mcp.md` - d-024, d-027, d-028, d-029, d-031, d-032, d-033, d-067, d-125: World/screen rendering and the client agent MCP. world/screen rendering, stretch fills, MCP bridge, test accounts, minimap and parchment, server streaming. Before changing rendering, the bridge, minimap or streaming.
- `decisions/ui-look.md` - d-034, d-035, d-036, d-037, d-039, d-046, d-047, d-048, d-064, d-082, d-140, d-143: UI look. text shadow, HD art, fallbacks, dialog insets and text styles, fonts, vsync, fades. Before styling UI, fonts or text rendering.
- `decisions/ui-scaling.md` - d-050, d-105, d-107, d-109, d-110, d-115, d-116: UI scaling and sampling. smooth UI and text scaling, title and header text, nearest sampling for the panel kit and action bar. Before changing UI filtering.
- `decisions/action-system.md` - d-040, d-041, d-042, d-043, d-044, d-045, d-049, d-052, d-053, d-061, d-062: Action system and time. actions, time sync, animations and NPC frame times, database and Schemata rulings, cut-over policy. Before actions, animation, frame pacing, database or config work.
- `decisions/graphics-protocol.md` - d-038, d-063, d-066, d-142: Graphics protocol. display features via the graphics protocol, batched tile drawing, sub-pixel camera, batch everything batchable. Before display, tile drawing, camera or draw-batching changes.
- `decisions/gameplay-scope.md` - d-054, d-055, d-056, d-057, d-058, d-059, d-060, d-065, d-069, d-083, d-084, d-086, d-087, d-088: Gameplay scope against 3.82. what 3.82 content and chat commands stay in or out against 2.20, magic and weapon rules, 2.20 bugs, prices, fish points, crafting. Before porting or removing original game rules.
- `decisions/items.md` - d-106, d-111, d-113, d-114, d-123, d-127, d-129, d-131, d-133: Items. what a use consumes, hero capes, Blonde Ore, purity. Before changing item consumption, hero items or capes.
- `decisions/item-data.md` - d-117, d-118, d-122, d-132, d-137, d-138: Item data. +N, LLF, wands, gendered weapons, weights, requirements. Before changing item rows.
- `decisions/localization.md` - d-139: Localization. player-facing text by dotted keys, database table and client JSONL. Before adding or changing text a player sees.
- `decisions/combat.md` - d-134, d-135, d-136: Combat and rolls. weapon skill of an attack, pendant strength and swing speed, even dice. Before changing weapon skills, swing speed or random rolls.
- `decisions/visibility.md` - d-112: Visibility. what is streamed of an invisible player. Before changing invisibility or entity streaming.
- `decisions/war-and-crusade.md` - d-068, d-070, d-071, d-072, d-085, d-121, d-124, d-146: Crusade and war units. 3.82 war units and their sides and costs, guild-dependent crusade duties, command hall hire links and flag page. Before changing crusade duties, war-unit summons or the command hall.
- `decisions/logout-and-saves.md` - d-119, d-120, d-126: Logging out and saves. what keeps a character in the world, status effects, linked saves. Before changing logout, disconnect or saves.
- `decisions/protocol-authority.md` - d-073, d-074, d-075, d-076, d-077, d-078, d-079, d-093, d-094, d-096, d-097, d-098, d-099, d-100, d-101, d-102, d-103, d-104: Protocol and server authority. cached server data, password characters, login limits, bank slots, server change, tester menu, bank and study checks, dead protocol ids, item-use pacing, teleport list, W3 chat/login. Before protocol, item-use or HH-0280/HH-0288 work.
