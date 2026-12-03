# Coding standards: structure (sect. 13-19)

*Part of the coding standards; index and quick reference: `.claude/docs/coding-standards.md`. Added 2026-11-29 so that every coding-rule decision is stated as a rule, with its d-id; the decisions files keep the quote and history. Sections continue from 12 so existing citations resolve.*

## 13. Code Layout: Code Lives With Its Subsystem (d-090)

- A function goes in the header and source file of the subsystem it serves (journal, chat, items, network messages and so on), as a free function in that subsystem's namespace or a member of the subsystem's own class.
- `CGame` (client) and `game.cpp`, client and server, keep only what is the game object's own job. They are not a catch-all: never add a function there for convenience, and move existing catch-all contents out by subsystem when touching them.
- Shared types keep only shared code. Client-only and server-only helpers go in a side-specific companion header and source beside the shared one. Example: `CGame::cache_process_item_config` belongs with items, in a client items companion beside the shared `item.h`.
- Helpers follow the namespace rule: the subsystem's named namespace, never an unnamed one (d-092, `naming.md`).

## 14. Function Size and Switches (d-091)

- A long function is a short sequence of calls to named functions, each doing one job its name states. There is no guessing what a function does.
- A `switch` over message ids, types or modes only dispatches: each case calls one small named function (or the switch becomes a lookup table of handlers), in that subsystem's files (sect. 13). Case bodies hold no inline logic.
- `switch` still has a `default` case (`language-use.md` sect. 9).

## 15. No Parallel Paths (d-036, d-049)

- Once a new version of an asset or code path exists and is verified, remove the old one. Do not keep a switch, fallback, legacy read path or dual backend for a migration.
- A fallback exists only when the user asks for one (d-036). Do not build extra functionality for no reason (d-049).

## 16. Rendering and Display (d-038, d-063)

- Display capabilities (refresh rate, window mode, resolution and refresh lists, apply) are part of the engine-neutral graphics protocol (the renderer and window interfaces). Each backend implements them its own way to meet the spec (d-038).
- Client code never calls a backend's own API (SFML or any other) directly for display or drawing; it goes through the graphics protocol (d-038).
- Bulk drawing, such as the map tile stage, is batched through the graphics protocol. The tile stage takes under 1 ms a frame, measured with `frame_trace` (d-063).

## 17. Dialog Content Clipping (d-082)

- Dialog content never draws outside its content area. Draw it under a scissor rect for that area, or keep it inside by hard layout constraints (fixed widths, wrapping, truncation).
- A client edit that sets a clip area restores the previous clip area afterwards.
- For CControls screens the same rule applies to control content: see `.claude/docs/ccontrols-reference.md` before changing a menu screen.

## 18. Database Models (d-043, d-044, d-045)

- Schemata models in code define table structure; `sources/database/<kind>/data/` keeps seed data and data migrations (d-044). The server's `ensure` creates and updates databases at startup: additive changes only, destructive ones refused outside DEV.
- Data splits into the databases `gamedata`, `player`, `world` and `logistics`, on SQLite (d-043). Server configuration is a tracked commented JSON template plus an untracked local override (d-044). Formulas are external files under `staged/server/formulas/`, not database rows (d-044).
- Schemata is a vendored external library, kept unedited in `sources/dependencies/external/schemata/` with `refresh.md` recording the commit. Never edit it, and never reference a local checkout (d-045). Refresh by replacing the whole export.

## 19. Tester Flag and Dead Protocol Ids (d-073, d-075)

- The tester menu is behind one compile-time flag, so removing it is a single definition change. Nothing that is not tester-only may depend on that flag (d-073).
- Delete every dead protocol id, in both directions: sent but never handled, or handled but never sent. A removed feature comes back later as new work (d-075).
