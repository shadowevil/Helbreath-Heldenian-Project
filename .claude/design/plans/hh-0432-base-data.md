# HH-0432 base data by id: packet and cache audit (index)

*Assessed 2026-11-30 (HH-0435, d-099), read-only: nothing was built or run. file:line is HEAD b2ad1acd; commits to 6e09f79b change only effect and spell drawing files, none cited here; HH-0390 and HH-0424 were dirty and were read at HEAD. Byte counts are derived by script from the packed structs at HEAD (every static_assert agreed) and from the world data rows.*

## Contents

- `hh-0432-base-data/security.md` - defects found on the way, worst first. Read before anything else; needs no protocol bump.
- `hh-0432-base-data/items.md` - every packet that carries item data, and the item cache entry. Read before editing an item packet.
- `hh-0432-base-data/entities-and-maps.md` - player and NPC bodies, owner names, maps, init data, teleports. Read before editing those.
- `hh-0432-base-data/other-domains.md` - magic, skills, recipes, quests, shops, guild, party, texts, padding, client hard-coded tables. Read before adding a cache.
- `hh-0432-base-data/equipped-and-colours.md` - characters drawn at select, creation and in the world; palette fallback site by site; missing items. Read before touching appearance or palette.
- `hh-0432-base-data/life-cycle.md` - the caches today against the ruling, and the target. Read before touching cache or login code.
- `hh-0432-base-data/tickets.md` - ticket order, which need the bump, questions for the user, unverified list.

Struct declarations by file and line: the last section of items, entities-and-maps and other-domains, "Struct lines".

## Evidence tags

**V** verified by reading the cited code, or by recomputing from files on disk. **D** derived (arithmetic, ordering, reachability). **U** unverified. Paths: `c/` sources/client, `s/` sources/server, `d/` sources/dependencies/shared.

## Findings in one page

| # | Finding | Tag | Where |
|---|---|---|---|
| 1 | Finishing a trade of a non-stackable item sends each trader the other's account name and plaintext password | V by code, U on the wire | security S1 |
| 2 | Four of eight caches can never be valid: items, balance, palette and attribute types. The server hashes other bytes than it sends | balance, palette, attribute types V, recomputed from the client's files and the server log; items V by reading, not recomputed | life-cycle L1 |
| 3 | Every invalid cache is downloaded twice, so each world entry costs 109,122 B of cache pages with a warm client | V path, D bytes | life-cycle L2 |
| 4 | Any TCP connection can download all caches with 14 bytes and no login | V by code | security S4 |
| 5 | A missing palette colour multiplies the sprite by black; 24 draw paths, none follows the ruling | V | equipped-and-colours |
| 6 | Ten of those index the palette with a signed `char`; a colour of 128 or more reads outside the array | V index, D trigger | equipped-and-colours |
| 7 | The hair dye potion resets created hair colours (32-47) to 0, which draws black hair | V | equipped-and-colours |
| 8 | Item packets are mostly id + instance already; the largest recurring repeat is the player body: 21 of 94 bytes | V, D | entities-and-maps |
| 9 | The biggest single repeats per message: BuildItem name 40 B, quest contents 38 B, NpcTalk 75 B, GizonItemChange 43 B, magic study 30 to 38 B | D | items, other-domains |

## Not repeated here

- Caps, formulas, prices and unit costs: `hh-0432-caps-cache.md` (HH-0434). Its `limits` blob is one of the caches carried by the life cycle here.
- Who decides a value: `hh-0432-authority.md` (HH-0433).
- **HH-0390 (dirty tree) already changes**: `PacketRequestRetrieveItem` 7 to 8, `PacketResponseRetrieveItem` to 9, MaxBankItems 1000 to 2000, `protocol_version` 5 to 6. Nothing in this audit edits those structs. If the user agrees, the changes here can share version 6, as long as 6 has not been released when they land.
