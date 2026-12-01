# HH-0609: map tiles and objects as sheets

*Cohesive; one topic of `hh-0609-asset-layout.md`. Draft 2, 2026-12-01, after the user's rulings (d-141). The trial tree is `staged/client/sprites_trial/` (untracked; the client does not read it).*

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

Today (read): the client projects the object's own picture (a third of its height, one pixel left per row) for sheets 200, 223 and 224, with six frames of 224 left out. Trees do not: they draw a baked black silhouette, sheet + 50. Nothing else has a drawn shadow; some pictures may have one painted in (not checked).

- `object.shadow.json` lists the 113 objects that cast one: 71 `standard`, 42 `tree`; an object not listed casts none.
- **Can the trees be projected?** Yes: fitted values (height 0.37 to 0.53, skew -0.26 to -0.83 per row) reproduce the baked silhouettes closely by eye; today's standard projection does not. Overlap with the baked pixels: standard 0.38 on average, fitted 0.77, worst 0.42 on thin branches, where a pixel's shift counts as a miss. Picture: `build/tiles_trial/shadows.png` (baked, standard, fitted).
- Each tree row carries its fitted values; one common pair for all trees is (0.432, -0.60). The 42 baked pictures go to the archive.
- The draw rule gains height, skew and offset; alpha stays day 140, night 70. How a baked shadow blends today has to be matched in the client.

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

1. Sheet size 2048 (recommended; the trial) or 4096.
2. Tree shadows: each tree's own fitted values (recommended, closest to today) or one common pair.
3. Painted-in text in the holiday rooms: the blacksmith's wall carries an advertisement with a price ("EXP Slates ... only $13.95") and "Happy Holidays" (d-140: no baked text). Cleaned by you, or left?
4. The 48 cells with an empty object: left and listed in `_dev` (recommended), or cleared in the map files.
5. Object names: generated now, real names by you as they matter (recommended).
