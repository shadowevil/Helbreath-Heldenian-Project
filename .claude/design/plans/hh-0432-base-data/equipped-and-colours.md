# Equipped characters and colours

*Assessed 2026-11-30, HEAD b2ad1acd, by reading. Rulings (d-099): "Since we display items on the character, sending the items and colors are essential"; "Fall back of not drawing any coloring if missing."*

## Contents

- What each screen reads
- What the drawing needs, and a subset
- What a missing colour does today
- Colour sites against the ruling
- The fallback to build
- When the item base is missing
- Order, sizes and times
- Live reload of items or colours

## What each screen reads

| Screen | Item data | Colour data |
|---|---|---|
| Character select (c/screen_select_character.cpp:405-433,542-556) | `LogCharacterEntry.appearance`: item_id > 0 as "worn", display_id, is_skirt, hide_armor. **No item cache lookup** | 8 colours and hair from the entry, RGB from m_color_palette |
| Character creation (c/screen_create_new_character.cpp:534-544) | none: appearance cleared, bare body | hair colour 32-47; palette |
| Other players in the world | same appearance in the body (c/equipment_indices.cpp:11-54). Item cache for the hero-set aura (c/aura_renderer.cpp:57-74) | same |
| Own character, paper doll, bags, ground, shops | item cache by id | instance colour; palette |

The palette reaches the client on the login connection before the character list (s/login_server.cpp:215-222, 164 B), unconditionally; balance and server config too. Creation and select cannot be reached without it unless the server's palette is empty or a send fails (send results are ignored). Items never come before the world: select works today only because display ids are repeated in the entry.

## What the drawing needs, and a subset

Drawing a worn item needs: displayId (2), isSkirt (1), hideArmor (1), and setId (2) for the world aura. With the id that is 8 B x 545 = 4,360 B, plus a glare byte if the hard-coded glare moves.

A small appearance cache ahead of the rest is **possible but not recommended**: it would be a second copy of item rows with its own hash and reload, and a subset that can be newer or older than the full cache (d-049). It would save about 27 KB once per content change. The whole item cache is about 31 KB after trimming (items.md), so send it whole, first.

## What a missing colour does today

- `m_color_palette` is 256 `Color`s initialised to black (d/render/primitive_types.h:12-17, c/game.h:339).
- `DrawParams::tint` **multiplies** (sources/sfml_engine/sfml_sprite.cpp:451-463): (0,0,0) paints the sprite solid black. White means no change.
- The world palette has 38 rows: 0 = (0,0,0), 1-21, 32-47. Ids 22-31 and 48-255 are missing, so black.
- `m_color_palette_loaded` is set but no draw code reads it, and rows are never cleared: after a reload a deleted id keeps its old colour.
- Index 0 means "no tint" for items, but **not for hair**: hair 0 takes row 0 and draws black.

## Colour sites against the ruling

Every site below differs from the ruling: a missing or unknown colour draws black. "Signed" marks an index held in a signed `char`: 128-255 becomes negative and reads outside the array (the wire field is u8; today's data only reaches 47).

| Site | Index | Signed | Index 0 |
|---|---|---|---|
| World equip layers, weapon, shield: c/render_helpers.cpp:52,75,114 | item colour | no | untinted |
| World hair: c/render_helpers.cpp:203 | hair | no | **black** |
| Select and creation layers: c/menu_character_draw.cpp:87,95,103 | item colour | no | untinted |
| Select and creation hair: c/menu_character_draw.cpp:136 | hair | no | **black** |
| Creation large body hair: c/screen_on_game_draw_objects.cpp:760,768 | hair | no | **black** |
| Paper doll item: c/dialog_box_character.cpp:158,165 | item | **yes** | untinted |
| Paper doll hair: c/dialog_box_character.cpp:422,450 | hair | no | **black** |
| Inventory: c/dialog_box_inventory.cpp:112-119 | item | **yes** | untinted |
| Bank: c/dialog_box_bank.cpp:159 | item | **yes** | untinted |
| Exchange: c/dialog_box_exchange.cpp:159 | item | **yes** | untinted |
| Upgrade, twice: c/dialog_box_item_upgrade.cpp:107,192 | item | **yes** | untinted |
| Sell and repair: c/dialog_box_sell_or_repair.cpp:63,99 | item | **yes** | untinted |
| Dragged item: c/screen_on_game.cpp:816 | item | **yes** | untinted |
| Tooltip name: c/screen_on_game.cpp:829 | item | **yes** | normal colour; missing = black text |
| Ground item: c/screen_on_game_draw_objects.cpp:203 | item | no (cast) | untinted |
| Ground name: c/screen_on_game_draw_objects.cpp:676 | item | no (cast) | normal; missing = black text |

Counted as lookups: 3 + 1 + 3 + 1 + 2 + 2 + 2 + 1 + 1 + 1 + 2 + 2 + 1 + 1 + 1 + 1 = 25 lines, 24 draw paths (the paper doll's tinted and tinted-alpha lines are one); 10 paths are signed.

Not palette lookups, so unaffected: **skin** (a body sprite chosen by owner type), **underwear** (colour 0, sprite by type), manufacture and shop pictures (drawn without colour), frozen and GM tints (constants), glares (constants; `dk_glare` tests colour 9 and item id), dye selection (no preview).

The tooltip name lines are text, not sprites. Recommendation: missing colour falls through to the ordinary name colour (special or white), which is "no colouring".

## The fallback to build

1. One palette type in its own header (d-090): `std::optional<Color> find(uint8_t id)`; nothing for id 0, for an id without a row, and before the palette is verified. Keep a presence flag per row; black may be a legitimate row, so presence is never guessed from RGB.
2. One helper that returns `DrawParams` from (palette, id, alpha): untinted when `find` is empty; keeps the alpha, so a locked item stays translucent.
3. All sites above call it, hair included. `item_color` becomes `uint8_t` end to end (d/item/item_instance_data.h:23, item.h, exchange slot v4).
4. A palette download fills a new table and swaps it. Never clear first, never fill in place.
5. Row 0 stays "no tint" and need not be sent.

Steps 1-3 need no bump. They also make hair 0 draw uncoloured, which hides R2; still fix the potion to step within 32-47 (the old 0-15 range mapped to +32) and convert stored 0-15 values. The user should confirm that mapping.

## When the item base is missing

Not covered by the quote: a question for the user. Today:

| Where | Missing item row |
|---|---|
| Worn items, select and world | drawn anyway, display_id is in the packet |
| Inventory, bank, paper doll, upgrade, drag and tooltip, ground | not drawn at all (early return) |
| Exchange, fishing, sell, repair, manufacture list | display_id 0 is looked up: a wrong picture if 0 is mapped, else the null sprite |
| Names | "Unknown" in some messages, empty in the exchange |
| Aura set | no aura |

After appearance is trimmed, worn items depend on the cache. **Recommended:** (a) do not show the select list or enter the world before items and colours are verified, so the case is an error, not a state; (b) if an id is still unknown (a reload racing a body packet), leave that one layer off and draw the body, hair and other layers; (c) in lists, show the slot with the null picture and the name "Item <id>" so the player can still drop or move it; never display_id 0; (d) log each id once and have the client report a stale cache, which triggers the enter-world check again.

## Order, sizes and times

Recommended on the login connection, after AccountLogIn succeeds: **manifest, palette, items, character list**, then the rest (limits, balance, NPCs, magic, skills, maps, attribute types, recipes, quests, teleports) while the player is at select. Balance and limits must also be there before creation opens (its preview reads formulas). The client shows the select screen when palette, items, balance and limits are verified; the others are required only at enter world.

| | Bytes | 1 Mbit/s | 10 Mbit/s |
|---|---|---|---|
| Cold today, all caches once | 65,192 | 0.52 s | 0.05 s |
| What a client pays today per enter, warm or not (life-cycle L2) | 109,122 | 0.87 s | 0.09 s |
| Target cold, items + palette | 31.3 KB | 0.25 s | 0.03 s |
| Target cold, everything | about 50 KB | 0.4 s | 0.04 s |
| Target warm | manifest: 8 + 36 B per cache, about 500 B | one round trip | one round trip |
| Enter world, caches unchanged | 38 B request, 8 B answer | 0 extra round trips | |

Times are size over bandwidth only (D); no latency, parsing or disk is included and nothing was measured. Character list: 4 x 84 = 336 to 4 x 64 = 256 B.

## Live reload of items or colours

Today:

- Colours: draw code reads the table every frame, so characters on screen recolour as the page arrives. `m_color_palette_loaded` goes false but nothing uses it. Deleted rows linger. Server clears its table before loading (s/config_reload.cpp:138-144); a failed load leaves it empty, and then no page and an empty hash are sent.
- Items: characters already on screen keep the display ids from their last body packet until they next appear or change state; own bags and ground items change at once. Two players can see different art for the same item meanwhile. Rows removed on the server stay on the client. Reload does not recompute worn display ids for viewers.
- A player at select gets nothing (pushes go to m_is_init_complete clients) and is caught at enter world only.

Target: whole new table downloaded and verified beside the old one, swapped between frames, then **one pass over map tiles (live and dead appearance), self, illusion appearance and the character list to resolve display id, skirt and hide-armour again**, plus open dialogs. Nothing blinks: the old table draws until the swap. Colours need no pass.
