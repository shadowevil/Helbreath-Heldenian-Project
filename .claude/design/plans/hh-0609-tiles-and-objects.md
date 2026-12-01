# HH-0609: map tiles and objects as sheets

*Cohesive; one topic of `hh-0609-asset-layout.md`. Draft 3, 2026-12-01, after the user's rulings (d-141). The trial tree is `staged/client/sprites_trial/` (untracked; the client does not read it).*

## Contents

- What is there (measured)
- The trial tree
- Formats
- Shadows
- What it supports that today's code cannot
- Tool and proof
- Open for the user

## What is there (measured over all 79 maps)

- 520 PNG files, 81.4 MB, 44 manifests; 454 numbered sheets, 88,079 frames. A map cell holds (tile sheet, frame) and (object sheet, frame).
- **Tiles:** 43,581 used, every one 32x32, opaque, pivot 0,0. 929 are exact copies of another.
- **Rooms:** 23 maps are interiors with a black surround. They show 8 different pictures (the 6 warehouse maps are one picture, and so on). Their 6,442 tiles are used by no other map, and neither are any of the holiday tiles: the holiday set is four of these rooms.
- **Objects:** 1,467 used, 1,450 different pictures. 37 references (48 cells) point at an absent or empty frame and draw nothing.
- **Unused:** 41,319 frames: 28,935 are copies of kept art, 4,285 blank, 2,149 copies of each other, 5,950 real art. 26 sheets are wholly unused; some files are loaded into no slot at all.

## The trial tree

```
sprites_trial/
  manifest.json                          master: pack, sub-manifest, hash
  world/manifest.json                    files, sizes, hashes of the three parts
  world/tiles/    tile.json   tiles_00..10.png          36,210 tiles, 75.0 MB, 11 sheets of 2048x2048 (the last one short)
  world/rooms/    room.json   8 rooms, 4 with _holiday   13.0 MB
  world/objects/  object.json object.shadow.json objects_00..03.png   1,467 objects, 14.2 MB
  archive/                               unused tiles (2 sheets), unused objects, baked tree shadows, unused.json
  _dev/usage.json                        which map uses what: comment data, never shipped
```

27 pictures and 6 manifests in place of 520 and 44. A map outside the rooms needs 2.2 tile sheets on average, 5 at most.

**Verified:** `trial_verify2.py` reads only the trial files and resolves all 43,581 tile and 1,504 object references of the 79 maps (3,122,376 cells) by number alone, normal and holiday, against the shipped art byte for byte, pivots, stand-ins and shadow list included: no difference, exit 0; 8 of 8 deliberate faults caught. Not verified: anything in the client.

## Formats

- `tile.json`: `ids` gives, per map sheet number, runs `[first frame, count, first tile id]` (4,035 runs). Sheet, row and column follow from the id. Deduplication and the gaps of unused tiles make the runs; without them it would be one row per sheet.
- `room.json`: a room is a tile sheet whose layout **is** the picture: `columns`, `rows`, the same `ids` runs, and a `variants.holiday` picture of the same layout. A map draws a room by its ordinary tile numbers, so neither the room nor the manifest knows any map, and the map files stay unchanged.
- `object.json`: one row per object: `id` (the map file's pair), kind, sheet, rect, pivot, and behaviour (`low_detail`, `fade_over_player`, `min_detail`, `lights`). Names are generated (kind, sheet, frame) until given.
- No manifest holds a map name (checked by search).

## Shadows

`object.shadow.json` lists the 124 objects that cast one (accepted by the user, 2026-12-01); an object not listed casts none, and tiles cast none. Page: `build/tiles_trial/object_shadows.html`.

| Kind | Objects | Data | Drawn |
|---|---|---|---|
| `tree` | 42 | height, skew, offset | projection of the tree's picture; black, 191 over the player (127 at night), as today |
| `ground` | 31 | none | barrels, crates, sacks, carts, rocks: the ground row per column is its lowest drawn pixel, rising at most 0.6 per column |
| `parts` | 24 | logs, faces, round bodies, stones, each point with its ground row | signposts, lamps, pillars, wells, banners |
| `frame` | 16 | logs with the ground row under both ends | legged objects |
| `deck` | 11 | shift (-79, 24), leg 64 | docks: deck shifted, legs by height; before all objects, because a dock's shadow falls on its neighbour's area |

A point at picture row y over ground row g falls at x - (g - y), g - (g - y) / 3. All but trees and decks at alpha 140, 70 at night. The client makes the shadow pictures once at load from these data (several parts overlap, so they are joined before the alpha). Measured against today's baked pixels: trees 9.8% differ ("Projection is fine"), docks 0.60 overlap. The docks in the sheets are the user's cleaned pictures (layer 1); the originals and layers are in `archive/objects/docks/`. Tools, to become part of `world_sheets.py`: `.claude/scratch/pm/{frame,post}_shadows.py`, `shadow_page.py`, `docks_deck.py`.

## What it supports that today's code cannot

| Rule | Today, by number in code | Then |
|---|---|---|
| Trees and their stand-ins | 100..199, four constants | `kind`, `low_detail` |
| Night lights | sheets 223, 370 to 382, 429 with frames and offsets | `lights` |
| Shadows | sheets and a list of monster ids compared with frames | `object.shadow.json` |
| Hidden at low detail | sheets 6 and 9 | `min_detail` |
| Holiday art | +10000 | `variants`, any season |
| Terrain, footsteps | none | `terrain` (room kept, empty) |
| HD art | none | `scale` per file |
| New art | a sheet, a code line, a free number range | a row and a picture |

## Tool and proof

`world_sheets.py` packs sources and fills rects; adding art never moves an existing id. The check reads the maps itself, so it needs no map data in a manifest, and fails on a reference without a place, a place without a reference, a copy, a stray file or a stale hash. `_dev/usage.json` is written for people. Deploy skips `_dev` and `archive`; the real move archives the original files byte for byte under `working/archive`.

Before the cutover: every map drawn whole the old and the new way, pixel by pixel; memory, load and frame time before and after (a 2048 PNG decodes 12 to 20 times longer than today's sheet, so it loads behind the map-entry fade or off the game thread); the client looked at.

## Open for the user

1. The 48 cells with an empty object: left and listed in `_dev` (recommended), or cleared in the map files.

Answered (d-141): sheets of 2048; painted holiday text left for now; object names up to the PM.
