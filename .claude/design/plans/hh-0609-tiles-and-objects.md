# HH-0609: map tiles and objects as sheets

*Cohesive; one topic of `hh-0609-asset-layout.md`. Draft 1, 2026-12-01. Nothing here is decided beyond the quote.*

User, 2026-12-01: "Ideally all of the map tiles need to converge into multiple sheet of tiles all using a manifest to reference the necessary map file information. While objects get their own set of sheets using an object.json manifest"; "Possibly reducing the number of files and increasing the support."

## Contents

- What is there (measured)
- Trial packing (measured)
- Proposal: files, tile.json, object.json
- What it supports that today's code cannot
- Proof that nothing moved
- Open for the user

## What is there (measured over all 79 maps, `.claude/scratch/pm/tiles_measure.py`)

- 520 PNG files, 81.4 MB, 44 manifests in `tiles/` and `objects/`; 454 numbered sheets, most 640x480.
- A map cell is 10 bytes: tile sheet and frame, object sheet and frame (four int16), and flags.
- **Tiles:** 43,581 different tiles are used, from 258 sheets. Every one is 32x32, fully opaque, pivot 0,0. 42,652 are different pictures; 929 are repeats (2%). No reference is missing.
- **Objects:** 1,504 different references, 1,467 of them with a picture, from 113 sheets, in 695 sizes and 723 pivots; 42 opaque, 1,425 cut out, none soft-edged. 37 references (48 cells) name a frame that is absent or empty: drawn as nothing today.
- The folders hold 88,079 frames; the maps use 45,085. 22 loaded sheets are used by no map. Sheet 238 is loaded twice (objects5, then objects6 over it). Sheet 1 is the only one used both as tile and as object.
- The holiday set is 16 more sheets, 4,800 frames, swapped in by number (+10000).

## Trial packing (measured; pictures in `build/tiles_trial/`, 1 px of edge repeated around each tile)

| | Files | MB on disk | Sheets a map needs, max / mean | Texture MB per map, max / mean |
|---|---|---|---|---|
| Tiles today | 258 of 520 | - | 51 / 11.2 | 63 / 14 |
| Used tiles, 2048 | 13 | 80.5 | 7 / 2.3 | 117 / 38 |
| Used tiles, 4096 | 4 | - | 3 / 1.4 | 201 / 93 |
| All tiles, 2048 | 23 | - | 10 / 2.8 | 168 / 46 |
| Objects, 2048 | 4 | 14.5 | 4 / 1.6 | - |

- 520 files become 17 sheets plus two manifests (19 or so with the holiday set).
- The cost is texture memory: a large sheet is loaded whole. 2048 stays well under the 512 MB budget (`sprite_residency.h`); 4096 gains nine files and triples the memory of a small map. **2048 is recommended.**
- Fewer sheets mean fewer texture switches while drawing. Not measured: frame time, load time and the hitch of decoding a 2048 PNG in play (about 12 to 20 times today's sheet), which has to be loaded behind the map-entry fade or off the game thread.
- Not tried: grouping by terrain, which should lower the sheets per map; grouping by map use did not (8 / 3.0).

## Proposal

```
assets/world/
  manifest.json
  tiles/   tile.json    tiles_00.png .. tiles_12.png
  objects/ object.json  objects_00.png .. objects_03.png
```

**Tiles** are addressed by one tile id. The map files are not changed: `tile.json` says where each old number pair lies, by range, because old frames stay in order:

```json
{ "format": 1, "tile_size": 32, "padding": 1, "sheet_size": 2048, "columns": 60,
  "sheets": ["tiles_00.png", "tiles_01.png"],
  "sets": [ { "name": "maptiles1_00", "map_sheet": 0, "frames": [0, 299], "first_tile": 0 } ],
  "terrain": { "grass": { "step_sound": "audio.character.step_grass" }, "water": {} },
  "tiles": { "terrain:water": [[8120, 8183]] },
  "variants": { "holiday": [ { "from": [1200, 1499], "to": 43600 } ] } }
```

- About 258 `sets` rows replace 43,581 references. Repeats are kept: removing 2% would break the ranges.
- Where it lies follows from the id: sheet = id / 3600, row and column from the rest. No frame table at all.

**Objects** have names, real footprints and behaviour; `object.json` has one row per object:

```json
{ "format": 1, "sheets": ["objects_00.png"],
  "objects": { "tree_oak_1": { "map": [104, 3], "sheet": 1, "rect": [2, 2, 118, 160], "pivot": [-43, -129],
    "kind": "tree", "shadow": "tree_oak_1_shadow", "low_detail": "tree_low_1", "fade_over_player": true },
    "lamp_post_2": { "map": [370, 9], "sheet": 0, "rect": [], "pivot": [],
    "lights": [ { "effect": "ms_crusade_casting", "at": [0, -32], "when": "night", "every_ms": 400 } ] } } }
```

- Names: proposed by us from a contact sheet, corrected by the user; 1,467 is a lot, so a set name and a number is enough to start (`house_wood_017`), and real names where behaviour hangs on it.
- Buildings are cut in vertical slices in the old art (seen in the trial). They stay slices at first; a `group` field can name the building they form.

## What it supports that today's code cannot

| Rule | Today, by number in code (read) | Then |
|---|---|---|
| Trees, their shadows and low-detail stand-ins | 100..199, +50, four constants (`tile_spr.h`) | `kind`, `shadow`, `low_detail` |
| Night lights and casting effects | sheets 370, 374, 376, 378, 382, 429 with frame numbers (`screen_on_game_draw_objects.cpp:378-408`) | `lights` |
| Shadow before the picture | sheets 200, 223, 224, a list of monsters | `shadow_pass`, `shadow_when` |
| Not drawn | sheets 6 and 9 | `hidden` |
| Holiday art | +10000 | `variants`, any season |
| Footsteps, terrain | none | `terrain` |
| HD tiles or objects | none | `scale` per sheet, as for the interface |
| New tiles | a new sheet, a code line, a free number range | a row and a picture; the tool packs |

Walkability stays in the map file: it is the server's.

## Tool

`sources/build_tools/world_sheets.py` packs `working`-side sources (one PNG per set or object) into sheets and fills rects; people edit names and behaviour, and a re-run keeps them. Adding art never moves an existing tile id. It checks every reference of all 79 maps and fails on a missing one; the 37 known empty ones are listed by hand, each with its map and cell.

## Proof that nothing moved

1. Every one of the 45,085 references, decoded through the new manifests, equals the old crop byte for byte, pivot included.
2. Every map drawn whole by the old and the new path, offscreen, compared pixel by pixel (79 maps, day).
3. The client looked at in six maps, with trees over the player, night lights and the holiday set.
4. Memory, load time and frame time before and after.

## Open for the user

1. Sheet size 2048 (recommended) or 4096?
2. Tiles no map uses (about 38,000 of 81,300): archived out of the client (recommended), or kept for new maps? Kept means 23 sheets.
3. Map files stay as they are, with old pairs translated at load (recommended), or are rewritten to tile and object ids later?
4. Terrain kinds and footstep sounds now, or only the room for them (recommended)?
5. The 48 cells with an empty object: cleared in the maps, or left and listed (recommended)?
6. Names: a file name per manifest as you said: `tile.json` and `object.json`.
