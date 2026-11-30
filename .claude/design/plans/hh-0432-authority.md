# Authority audit: what the server decides, what stays in the client (HH-0433, part of HH-0432)

*Assessment, 2026-11-30: the server already decides most of the game (movement speed, cadence, mana, item identity, shop stock, trade, bank, stats, GM levels). One critical hole is left (a bow hits any tile of the map), four high ones (attack direction, manufacture materials, instant combat logout, invisible enemies sent to every client), and a long tail of requests with no place, distance, state or rate check. All but a few fixes are server-only. Read-only audit by reading; nothing was run or tried live.*

Lines are of HEAD `b2ad1acd` (2026-11-30). `S/` is `sources/server/`, `C/` is `sources/client/`.

## Contents

- `hh-0432-authority/inventory.md` - method, ranks, and who decides each rule today; read before touching a subsystem's checks.
- `hh-0432-authority/critical-and-high.md` - A1 to A5; read before editing combat reach, swing direction, manufacture, logout or invisibility.
- `hh-0432-authority/medium-a.md` - A6 to A14; read before knockback, confusion, lag protection, poison, casts, quests, aimed items, fishing.
- `hh-0432-authority/medium-b.md` - A15 to A23; read before crafting tools, trade, war units, teleports, resurrection, chat pacing, creation, deletion, bans.
- `hh-0432-authority/low.md` - L1 to L19, and what is already checked; read before filing a small authority fault.
- `hh-0432-authority/rest.md` - the older audit item by item, what stays client and why, settled items, unverified list.
