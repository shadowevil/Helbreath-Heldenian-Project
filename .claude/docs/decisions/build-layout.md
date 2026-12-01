# decisions: Build layout, deploy and generated files

*Sidecar of `.claude/docs/decisions.md` (top index, scope rule and entry format live there; the Contents block below lists every entry). Each entry is a settled user ruling with the user's exact quote.*

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-003 Layout: sources, bin, build, staged, game. Before moving or writing build output.
- d-004 Static files change only in `staged/`. Before editing under `game/`.
- d-005 Client configs generated and persist; deploy never overwrites them. Before changing deploy or client settings.
- d-006 Server configs (`server_config.json`, `gameconfigs/`) generated and persist. Before changing deploy or server config.
- d-007 Solution file at the repo root. Before moving project files.
- d-128 Builds run one at a time on at most half of the CPU. Before starting a build.
- d-141 Assets are rearranged under a master manifest with sub-manifests. Before adding, moving or naming an asset.

## d-003 Layout: sources, bin, build, staged, game; deploy

- Date: 2026-11-23.
- Quotes: "Can we also clean up our Sources folder to be just that sources? Not build artifacts?"; "We should move all build artifacts into a build folder in the base directory, then a separate bin/<project>/*.* for actual end-user files."; "bin is the build binaries"; "game is assembled by the build, staged is the source/reference - when we build we build the necessary bin files - then we deploy. Deploy means actually building the game/*/* directory with the staged files".
- Decided: `sources/` holds sources only; build artifacts go to `build/`, binaries to `bin/<project>/`; `staged/` is the tracked source of static files; `game/` is assembled by deploy.
- Recorded in: CLAUDE.md "Build and deploy"; `.claude/docs/build.md` "Layout and deploy"; enforced by `sources/build_tools/deploy.py`.

## d-004 Static files change only in staged/

- Date: 2026-11-23.
- Quote: "that way any changes always stay in sync, and staged is the only place we make modifications to static files that aren't compiled".
- Decided: `staged/shared/mapdata` is the source and deploy copies it to `game/`; static files are edited in `staged/` only.
- Recorded in: CLAUDE.md "Build and deploy"; `.claude/docs/build.md`.

## d-005 Client configs are generated and persist

- Date: 2026-11-23.
- Quote: "Those are generated and persist throughout builds".
- Decided: client configs such as `settings.json` are generated at runtime, nothing for them goes in `staged/`, and deploy never overwrites them.
- Recorded in: CLAUDE.md "Build and deploy"; `.claude/docs/build.md`; enforced by `sources/build_tools/deploy.py` protected paths.

## d-006 Server configs are generated with defaults and persist

- Date: 2026-11-23.
- Quote: "These should be generated with default values upon runtime and persisted through consecutive runs".
- Decided: `server_config.json` and `gameconfigs/` are generated with defaults at runtime and kept between runs; deploy never overwrites them.
- Recorded in: CLAUDE.md "Build and deploy"; `.claude/docs/build.md`; enforced by `sources/build_tools/deploy.py` protected paths.


- Superseded in part by d-044 (2026-11-26, HH-0142 database migration).
## d-007 The solution file lives at the repo root

- Date: 2026-11-23.
- Quote: "yes it should" (answering whether `Helbreath.sln` moves to the repo root).
- Decided: `Helbreath.sln` sits at the repo root.
- Recorded in: `.claude/docs/build.md`.

## d-128 Builds run one at a time, on half of the CPU

- Date: 2026-11-30.
- Quotes: "we need to limit builds to 50% of the CPU"; "OR run builds in succession not parallel".
- Decided: every build or compile by a session or agent goes through `.claude/tools/build_slot.py`, which runs them one after another on half of the threads.
- Recorded in: `CLAUDE.md` (Build and deploy), `.claude/docs/build.md`.

## d-141 Assets: a new layout with a master manifest and sub-manifests

- Date: 2026-12-01.
- Quote: "I want to work on the asset layout which is fairly lack luster - we need to do some re-arranging and finally get a master asset manifest with sub-manifests".
- Decided: the assets are rearranged, and one master manifest points to sub-manifests. The layout itself is not decided yet.
- Added 2026-12-01: on the proposed folder layout: "Yes, refine it". "Ideally all of the map tiles need to converge into multiple sheet of tiles all using a manifest to reference the necessary map file information. While objects get their own set of sheets using an object.json manifest". Decided: map tiles become a few sheets with one manifest that carries the map file references; objects become their own sheets with `object.json`.
- Added 2026-12-01: "smaller maps like inside building maps can remain their own sheet, constructed as a whole instead of chunked. Same with the holiday maps"; "We would also want to dedupe tiles if there are any that are 100% exact pixel matches"; "Flag any unused tiles in any map file and move them to archive"; "We should also create an object.shadow.json - which lists which objects have shadows. Since all shadows "should" be created dynamically now instead of baked?"; "For the manifests the tiles should not need to know about which maps use what - unless that is comment data. But it should not be shipped"; "Tiles or objects*".
- Decided: interior and holiday rooms are whole pictures; exact duplicate tiles are kept once; tiles no map uses are flagged and archived; shadows are listed in `object.shadow.json` and drawn, not baked; tile and object manifests know nothing of the maps that use them, and data on that is comment data that does not ship.
- Added 2026-12-01, shadows: "it needs to look realistic"; tree shadows solid black as today, fading over the player: "As today"; whether they must match to the pixel: "Projection is fine"; barrels, crates and carts grounded: "Yes, use them"; "any frame that is 32 wide or 32 height or both should not be considered"; the signpost keeps its shadow: "Yes"; "Ideally tiles should not have shadows". On the whole: "Much better."
- Added 2026-12-01, the rest: sheet size 2048: "Yes"; painted text in the holiday rooms: "For now leave it"; item pictures: "Right now we use an atlas by item_id with a manifest that connects everything together already"; keep that atlas and manifest, only in a new place: "Yes, keep it".
- Added 2026-12-01: "if we are combining the jsons into the sprite files then we need to rename sprite_trial to data_trial that way it's accurate to what it's doing - but yes your recommendation is fine". Decided: the tree that holds pictures and their JSON is named data (the trial is `data_trial`); worn animations are their own `equipment` category beside `items`.
- Added 2026-12-01: "Then we should put all UI into it's own user_interface folder but each frame should be it's own file, while sliced or put together in post frames stay together on the same sheet". Decided: a `user_interface` category, one file per frame; frames that are sliced or put together stay on one sheet.
- Added 2026-12-01, on panel_kit.png: "These should probably be split up as well"; on the map kit: "Same thing with the map_kit and we should place each of the map folders in a deeper folder named appropriately but only the png files with a manifest". Decided: both kits are split, the map pictures in one folder with one manifest.
- Added 2026-12-01: "We should also probably start the process of adopting the new HD remakes".
- Added 2026-12-01: "The screens with buttons should probably move into small_buttons or a more universal button system". On the main menu's Log In, New Account and Exit label pictures: "The text here is no longer used - so we can discard that entirely".
- Added 2026-12-01, on the character select and create screens: "The panels should not have baked on insets - we should be using the 9 slice insets". Adopt the remakes in `helbreath-ui-components` ("These").
- Added 2026-12-01: "Your recreations are perfect - lets drop the baked UI panels, build it during runtime and then we can drop a few screens and save some storage, screens in question will be main menu, loading screen and create new account screen"; "Exit screen as well can be converted to using the new setup"; the login screen likewise (its blank picture was given). "icon.png" and "logo.png" "should be used on the screens with the darker brown background"; "Our goal is to position everything as it is now".
- Added 2026-12-01, minimaps: "Or well minimaps can join world it's not as big as I thought" (replaces "minimaps should be their own file").
- Added 2026-12-01, effects: "Lets do effects and we will want to name them intelligently as previously the naming was not that great".
- Added 2026-12-01, effects: one sheet per spell, or per thing that is not a spell: "Ideally we should create an effect sheet per spell or effect frames"; "Might end up with duplicate assets but still"; asked whether the generic parts (ground light, particles, casting circle, twinkle, cast sparkle) are shared: "Yes, share generics".
- Added 2026-12-01, Energy Ball (the soccer ball): "Not really used anymore so archived is fine".
- Added 2026-12-01, entities: "I would split the creatures up by creature, npc, player, crusade etc..."; "the folder can be called entities"; the training dummy "is considered a creature".
- Added 2026-12-01: "copy fonts music and sounds into the data_trial under general folder".
- Added 2026-12-01, files: "The files should be saved as png" (large file size, fastest saving); "When we move to storing them in hba format, we store them as raw pixel data and let zlib handle the compression".
- Added 2026-12-01: "Licensing should remain out in a licensing folder in the base client folder".
- Added 2026-12-01, sounds: "should also be named for what they do not a generic character and numeric"; "The creature sounds should be foldered by creature name"; "If not used, moved to archive".
- Recorded in: the asset layout ticket.
