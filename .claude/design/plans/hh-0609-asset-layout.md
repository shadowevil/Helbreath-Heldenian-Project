# HH-0609: asset layout, a master manifest with sub-manifests (d-141)

*Cohesive; one plan. Draft 1, 2026-12-01: the user approved the direction ("Yes, refine it"), not the details. Open points at the end.*

Facts are tagged (m) measured, (r) by reading, (p) proposed.

## Contents

- Tree, manifests, ids and names
- How each kind is addressed
- What goes away
- Loader, tool and deploy
- Waves
- Open for the user

## Today, beyond the ticket's table

- Equipment is twelve sprites per gender and item, by number: `display_id * 12 + pose` (r, `sprite_id.h`); bag and ground pictures are frames of one `item_atlas`, joined by `contents/ItemSpriteMetadata.json` (r).
- A creature folder is 40 numbered sheets (m, ogre); which number is which action and direction is only in code (r).
- Tiles and objects fill one number space: `make_tile_spr("tiles/sinside1", 70, 27)` puts 27 sheets at 70. Map files hold those numbers (r, `screen_loading.cpp`).
- 572 `.tail.bin` files, 0.04 MB together (m), keep pak leftovers the manifests call "unused by the client".
- Every manifest carries pak provenance: file header, sha of the pak, offsets, colour keys (m, 261 of 262).
- The client writes `contents/contents1000.txt` (the news) into the asset tree at run time, so deploy has a special case (r, `deploy.py:93`).
- 36 path literals and 109 `make_sprite` / `SpriteLoader::open` lines in the client (m, grep).

## Tree (p)

```
staged/client/assets/
  manifest.json                     master
  ui/manifest.json
    hud/ panels/ cursors/ front_end/ fonts/
    dialogs/inventory/ dialogs/crafting/ dialogs/alchemy/ dialogs/slates/ dialogs/crusade/
  world/manifest.json
    tiles/<set>/ objects/<set>/ minimaps/ parchment/
  characters/manifest.json
    bodies/<skin>_<gender>/ hair/<gender>/ underwear/<gender>/ pets/<kind>/
  equipment/manifest.json
    weapons/<item>/ shields/<item>/ armour/<item>/ capes/<item>/ helms/<item>/
  items/manifest.json               the three atlases and ItemSpriteMetadata
  creatures/manifest.json
    <creature>/
  effects/manifest.json
    <effect>/
  audio/manifest.json
    music/ character/ creature/ effect/
  data/manifest.json                localization JSONL, recipes, animations, item pictures
```

- Changed from the first sketch: equipment is apart from characters, because it is 97 folders against 10 and grows with items; `data` holds only what people or tools edit.
- `mapdata` stays in `staged/shared`: it is the server's too.
- Names are lowercase `snake_case`, no `+1`, no dots, no pak numbers. Two spelling fixes need the user's word (below).

## Manifests (p)

Master, one entry per sub-manifest:

```json
{ "format": 1, "packs": { "ui": { "manifest": "ui/manifest.json", "sha256": "..." } } }
```

Sub-manifest, one entry per asset, two parts:

```json
{ "format": 1, "pack": "ui", "assets": {
  "dialogs.inventory.bag": { "type": "sprite", "image": "dialogs/inventory/bag.png", "scale": 2.65,
    "frames": { "bag": [0, 0, 600, 498, 0, 0] }, "sha256": "..." } } }
```

- `type`: sprite, sheet_set (creatures, equipment), tile_set, font, sound, music, data.
- People write names, frames, scale, pivots, texts' places. The tool writes only hashes and sizes, and never reorders or renames.
- Big packs (creatures, equipment, tiles) list one line per folder pointing to `<folder>/manifest.json`, so one creature's change touches one small file. That is the third and last level.
- `scale` replaces the kits' own "about 2.4 atlas px per game px": HD and original art load the same way (d-035).
- Provenance of the paks moves to one archive file outside the shipped tree.

## Ids

- Dotted, `<pack>.<kind>.<name>[.<frame>]`, the localization's style (d-139): `ui.dialogs.inventory.bag`, `creatures.ogre`, `audio.music.aresden`, `ui.fonts.black_chancery`.
- A typo is a compile error: the tool generates one header of id constants; the client names assets by those only. Ids built from data (creature by npc type, equipment by item) are resolved once, at load, and every miss is reported in one list.

## How each kind is addressed

| Kind | Key | Files |
|---|---|---|
| Dialog, HUD, kit art | id and frame name | one image per sheet, named |
| Creature | npc `sprite` column names the folder | `<action>.png`, frames by direction; today's 40 numbers become action and direction in the manifest |
| Body, hair, equipment | pose name (12) and gender | `<gender>_<pose>.png` |
| Inventory, ground, equip picture | item id to frames in `ItemSpriteMetadata`, **kept as it is** (user, 2026-12-01); it moves to `items/` | the three atlases, unchanged |
| Tile and object | **the map files' number**, kept; the set has a name and its first number | `<set>/<n>.png` with the range checked against the manifest |
| Effect | name; the number table moves to data | `<effect>/` |
| Sound | name in place of c12, m7, e45; the numbers the server sends map to names in the audio manifest | `.wav` |
| Music, minimap, parchment | map name | as today |

## What goes away

- `sprites/index.json`, `gen_sprite_index.py`, `hud_kit.json`, `panel_kit`'s and cursors' own formats, `ItemSpriteMetadata.json`.
- The fallback to reading folders when the index is missing (d-049).
- 572 `.tail.bin`, two `gude-*.log`, empty sheets and colour-key fields, after the inventory shows that nothing reads them.
- `contents*.txt` and `lan_eng.h` text: HH-0601. `contents1000.txt` becomes runtime state (`cache/news.txt`), out of the asset tree.
- Baked text (d-140), as each dialog's HD art arrives.

## Loader, tool and deploy

- One `asset_library` in `sources/dependencies/shared/assets/` reads the master and the sub-manifests at start and hands out sprites, fonts, sounds and files by id; loading stays lazy where it is today (sprite residency).
- A missing or malformed manifest, or a file it names, stops the client with a message naming the asset. No second path.
- `sources/build_tools/assets.py --check | --write-hashes`: fails on stray, missing, duplicate or wrongly cased files, unknown ids, frames outside the image, stale hashes. `build.ps1`, the Linux scripts and deploy run `--check`.
- Deploy already removes files it put there, so moves clean up `game/`.

## Waves

Each wave: `git mv`, the client cut over in the same commit, both builds, the client looked at, a separate review. No wave leaves two ways to load the same asset.

1. Inventory (read-only): every asset, who uses it, what is unused; a picture list for the user.
2. `asset_library`, the tool and `--check`, with `audio` as the first pack (small, and nothing drawn moves).
3. `ui`: fonts, front end, cursors, kits, dialogs (HH-0608's art arrives in the new form).
4. `items` and `equipment`.
5. `creatures` and `characters`.
6. `effects`.
7. `world`: tiles and objects last, the largest risk (every map).
8. `data`; removal of the old formats, and `--check` made binding.

Order against other work: HH-0608 can land before wave 3 (and move with it) or inside it; HH-0601's client JSONL goes straight to `data/`.

Tiles and objects: `hh-0609-tiles-and-objects.md` replaces the tile row above and point 1 below; read before any work on `world`.

## Open for the user

1. **Tiles and objects keep their map numbers** (recommended): `.amd` files store them, and renumbering would rewrite all 79 maps.
2. **Hashes are checked in the build and by deploy, not at client start** (recommended): about 360 MB would be read on every start. A start check is cheap for manifests only.
3. **Manifests ship as plain JSON** (recommended).
4. **Creature and equipment sheets are merged per action** into one image with named direction frames, or kept as today's images under new names? Recommended: kept now; merging is an art job and can follow pack by pack.
5. **Sounds: are names given by us from what plays them, or listed for you to name?** Recommended: proposed by us, you correct the list. 227 files.
6. **Spelling**: `bastad_sword` to `bastard_sword`, `bodice1/2` and the `_ms.20` wands to names after their items?
7. **HD art sources** stay in `working/`, only the shipped form goes to `assets/` (recommended).
