# HH-0609: asset layout, seven packs and a master manifest (d-141)

*Cohesive; one plan. Draft 2, 2026-12-01, rewritten to what the user decided and the trial holds. Rulings and quotes: `.claude/docs/decisions/asset-layout.md` (d-141), `localization.md` (d-139). Measurements and dead ends: HH-0609.*

Tags: (d) decided by the user, (t) built in the trial and checked by hash or pixel, (p) proposed, not decided.

## Contents

- Where things are
- Tree
- Manifests and ids
- Archives
- Text and data
- What goes away
- Client and tools
- Order of work
- Open for the user
- Found on the way

## Where things are

- `staged/client/data/` is the real tree: wave by wave the packs arrive there and the old folders go (HH-0615 first: fonts, music, config). `staged/client/data_trial/` is the trial: 3240 files, 584.5 MB, untracked; **no code reads it**. Deploy copies all of `staged/client`, so move it out of `staged` before any deploy.
- `working/archive/data_trial/archive/` holds what nothing uses; `working/archive/data_trial/_dev/` maps every new name to today's file and holds the server text draft (d). Neither is in git.
- `tools/hba/hba_pack.py` packs and verifies; its output is `build/hba_trial/`.
- The scripts that built the trial are in `.claude/scratch/pm/` (gitignored). Each move into `staged` has to be repeatable by a tracked tool (p).

## Tree (d, t)

```
data_trial/
  general/         master.json, manifest.json
    fonts/  music/  sounds/<group>/  sounds/<kind>/<entity>/{walk,attack,hurt,death}.wav
    localization/client.jsonl   config/{animations,effects,item_sprite_metadata}.json
  world/           tiles/ rooms/ objects/ minimaps/
  items/           atlas/
  equipment/       <item>/
  user_interface/  user_interface.json, buttons/ crafting/ crusade/ cursors/ doll/ hud/ inventory/ magic/
                   map_kit/ panel_kit/ screens/ slates/
  effects/         <group>/<sheet>.png
  entities/        <kind>/<entity>/<action>.png + entity.json
```

- **world:** `hh-0609-tiles-and-objects.md` is its plan; read it before any work there.
- **user_interface:** one file per frame; frames that are sliced or put together stay on one sheet. Front-end screens are drawn from pieces (HH-0612); HD bag and pots are HH-0608.
- **effects:** 94 sheets, 258 sets, one sheet per spell or thing; generic parts are shared, in `shared/`.
- **entities:** kinds creatures, npcs, crusade, heldenian, players, pets; 95 entities, a row per direction.
- **items:** the atlases are as today; their metadata is in `general/config`.
- **equipment:** folders as today, numbered pictures and pak-era manifests. The only pack not converted to named files yet (see Open).
- **sounds:** 290 files named for what they do; a sound two creatures share is in both folders.
- Pictures are PNG at zlib level 1. Font licences stay out, in `staged/client/licensing/` (done, not deployed).
- `mapdata` stays in `staged/shared`: the server reads it too.

## Manifests and ids

- `general/master.json` names each pack's `manifest.json` with its sha256; each pack manifest lists its parts' files with size and sha256 (t: 7 manifests, 3232 files).
- What describes pictures sits beside them: `entity.json`, `object.json`, `tile.json`, `room.json`, `minimaps.json`, `user_interface.json`, `screens.json`, the kits' files.
- Manifests know nothing of who uses them; such comment data does not ship (d).
- Config JSON goes to `general/config/` (d); `animations.json`, `item_sprite_metadata.json` and `effects.json`, whose sheet paths are from the effects pack's root.
- Ids are dotted like the localization's: `entities.creatures.ogre`, `user_interface.inventory.bag` (p). A tool generates one header of id constants, so a typo is a compile error; ids built from data (creature by npc type, equipment by item) are resolved once at load and every miss is reported in one list (p).
- **Display ids (d):** what the server names (entities, effects and so on) is a number, `display_id`, as for items; the client looks it up. An explicit number per entry, never its position (p). This settles ids built from data.
- Map files keep their tile and object numbers; the sheets' manifests carry them (`hh-0609-tiles-and-objects.md`).

## Archives (d)

- Seven `.hba` files, one per pack, HBA1 by hba-lib's spec, zstd level 9, no encryption (p). Used like Blizzard's MPQ: the base set does not change, a patch is a small archive on top of the mount stack.
- A PNG becomes raw RGBA pixels; a WAV is stored whole; JSON, JSONL, fonts and the minimaps' JPGs are data entries. Entry paths are the tree's, with folder and extension, so manifests keep naming the same files.
- Measured (t): 329.4 MB; every entry equal to the tree; hbacli verify accepts all seven. Against the loose tree, decoding is 4.4 times faster and an uncached disk read 7 times. One archive or seven makes no difference in loading; seven makes a save or a repack touch one pack.
- entities.hba is 104.5 MB: over a 100,000,000-byte cap, under hba-lib's 104,857,600.
- **Frames go into the archive (d):** a sheet becomes a spritesheet entry (type 2), whose 12-byte record is our x, y, w, h, pivot_x, pivot_y. It has no place for set names, color keys, ids or `kind`: one small JSON per pack keeps display_id, sheet, and each set's first frame and count (p). Not built; `hba_pack.py` writes images (type 1) today.
- The archive lists its own entries, sizes and hashes, so the pack `manifest.json` files need not ship (p); they stay for the loose tree's check. `master.json` becomes the loader document (user's proposal): packs, order, and what is loaded at start, on map entry or on demand.

## Text and data (d-139)

- `contents/` is gone. `general/localization/client.jsonl` (69 entries, `{"key": ..., "enUS": ...}`): game messages, crusade, the magic tower, help ("Coming soon..." for now).
- Server text, in the database and cached at login: 24 entries drafted in `_dev/server_localization/server.jsonl` (NPC talk and quests). The wording of `quest.talk.rear_invasion` is the PM's.
- Recipes come from the server as cache: HH-0484. The news (`contents1000.txt`) becomes runtime state in the client's `cache/` (p).
- English is corrected; the texts before are in `_dev/english_before/`.
- Text in `lan_eng.h`, in the code and in table rows: HH-0601.

## What goes away

- `sprites/`, `contents/`, `sounds/`, `music/`, `fonts/` in `staged/client`; `sprites/index.json` and `gen_sprite_index.py`; `gen_client_recipes.py`; deploy's seed-only entry for contents1000.
- The numbered sprite slots and `make_sprite` / `make_tile_spr` tables in `screen_loading.cpp`; the fallback to folders (d-049).
- 572 `.tail.bin` and the pak provenance in manifests.

## Client and tools (p)

- One `asset_library` in `sources/dependencies/shared/assets/`: mounts the archives, reads master and manifests, hands out sprites, fonts, sounds and files by id. A missing or malformed manifest, or a file it names, stops the client with a message naming it. No second path (d-049).
- Loading: open an archive, process it, close it, one pack at a time (the user's loading process); sprites stay lazy where they are today, which needs the archive kept open. Which packs are which is settled by measuring in the client.
- hba-lib is linked as a prebuilt library, on Windows and Linux. It is the user's own repository: we consume it and report faults.
- `tools/hba/hba_pack.py` still lacks: splitting, patch archives. A `--check` in the builds and deploy: stray, missing, duplicate or wrongly cased files, unknown ids, frames outside their picture, stale hashes.
- Deploy ships the seven archives, not the tree.

## Order of work

Each wave: the pack's loader, the client cut over in the same commit, both builds, a separate review, the client looked at. No wave leaves two ways to load the same asset. Started 2026-12-01 ("Then start the conversion so we are using the data folder and getting rid of the old layout"), from loose files in `data/`; the archives come when hba-lib is linked.

1. Linking hba-lib on both platforms; `asset_library`; the tracked build of the tree; `--check`.
2. `general`: sounds, music, fonts, config. Small, and nothing drawn moves.
3. Localization client file, with HH-0601 (HH-0613 and HH-0614 wait for it).
4. `user_interface`, with HH-0608 and HH-0612.
5. `items` and `equipment`.
6. `entities`, then `effects`.
7. `world` last: the largest risk, every map.
8. Old formats and folders removed, `--check` binding, archives in deploy.

## Open for the user

1. **Equipment:** name its pictures and drop the pak manifests as the other packs do (recommended), or keep as is? With it the spellings: `bastad_sword`, `_+1`, the `_ms.20` wands.
2. **Hashes** checked in the build and by deploy, not at client start (recommended; archives check each entry as it is read).
3. **How hba-lib reaches this repository:** prebuilt library and headers in `sources/dependencies` (recommended), or its sources.
4. **Split cap:** none (recommended while players get patch archives), or a number.
5. **Minimap JPGs:** stay JPG (recommended, 5.8 MB), or pixels like the rest.
6. Wide 48x33 buttons keep or squares (recommended keep); 48 empty object cells; music names (`maintm` to `main_theme`); placeholder names of the crusade units and buttons; talk text for McGaffin, Perry and Devlin.

7. **`equipment` into `items` as `items/models/`** (user's proposal; recommended): six archives; items plus models is 59.4 MB.

## Found on the way, not changed

HH-0609 holds the list: effect 103 loaded by nothing, fire wyvern death one direction off, ground petals, Heldenian gate pictures in the wrong slots, missing minotaur and Abaddon sounds, the centaur's death sound, crusade texts whose claims the server does not match. Bugs filed: HH-0613, HH-0614.
