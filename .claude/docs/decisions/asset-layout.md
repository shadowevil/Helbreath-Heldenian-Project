# decisions: Asset layout

*Sidecar of `.claude/docs/decisions.md` (index, rules there). One cohesive ruling, kept whole.*

## Contents

- d-141 Assets are rearranged under a master manifest with sub-manifests. Before adding, moving or naming an asset.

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
- Added 2026-12-01, Energy Ball (the soccer ball): "Not really used anymore so archived is fine"; then "Unarchive it if the server still spawns it" (it does): `entities/crusade`.
- Added 2026-12-01, entities: "I would split the creatures up by creature, npc, player, crusade etc..."; "the folder can be called entities"; the training dummy "is considered a creature".
- Added 2026-12-01: "copy fonts music and sounds into the data_trial under general folder".
- Added 2026-12-01, files: "The files should be saved as png" (large file size, fastest saving); "When we move to storing them in hba format, we store them as raw pixel data and let zlib handle the compression".
- Added 2026-12-01: "Licensing should remain out in a licensing folder in the base client folder".
- Added 2026-12-01, sounds: "should also be named for what they do not a generic character and numeric"; "The creature sounds should be foldered by creature name"; "If not used, moved to archive".
- Added 2026-12-01, contents: lay them out in the trial: "Yes, contents"; "contents can be in general as well".
- Added 2026-12-01: the game messages, crusade and help texts are in the localization; recipes and quest texts come from the server as cache (quotes: d-139).
- Added 2026-12-01: "animations can sit under config or something"; "Which we can move any config jsons into".
- Added 2026-12-01, archives: "So we should have 7 hba files" (general, items, user_interface, world, effects, entities, equipment); "the manifest.json in the base folder can go into general"; "we can call it master.json or something". `.hba` is used "the same way blizzard uses MPQ files".
- Added 2026-12-01: "Then 7 is fine and zstd is what we use - I just thought zlib"; "We will use level 9 of zstd". Replaces "let zlib handle the compression" above.
- Added 2026-12-01: "Then start the conversion so we are using the data folder and getting rid of the old layout"; "the `ItemSpriteMetadata.json` should move into general/config and be renamed to follow the snake casing standard".
- Added 2026-12-01: "item_atlas can just be named atlas".
- Added 2026-12-01: effects.json "Can be moved to general/config".
- Added 2026-12-01: "We will want to be following a display_id standard as we do for items, so the server only has to set a number and the client just has to look it up"; "Entities, effects, etc.." Decided: what the server tells the client to show or play is a display id, a number the client looks up.
- Added 2026-12-01: "I am noticing that the hba files don't have frames - so we will need to translate the json files we have that outline frames, into the hba format as intended". Decided: frame tables go into the archives' spritesheet entries.
- Added 2026-12-01: "master.json could turn into the main loader document which tells the client how and what and when to load files".
- Added 2026-12-01: "Also hba already generates a manifest file".
- Added 2026-12-01: "equipment and items could technically merge under items as equipment can be renamed to models".
- Added 2026-12-01: the user approved both ("Yes, both"): equipment becomes `items/models`, six archives; frames into the archives. "Ideally frame data should be per png as a pair `<name>.frames.json` and `<name>.png`".
- Added 2026-12-01: "All config jsons should live in general/config/"; "manifest.json should not get added to the archive either"; "You don't need to archive them - they just need to be omitted - as on our end we can use it as a hash table of actual assets to detect change". .frames.json files are not stored in the archives either ("the frames.json still show up in the hba file").
- Added 2026-12-01: "The only thing configs need to have is the information the game needs, nothing more nothing less - if needed we can add a comment tag, but that is it"; "If the client would not or does not need to use it then it should be gone"; file names derive from the base path; "every png should have frame(s)"; "the width and height need to be set into the sheet information not a json"; "all sheets should have a 2px gap and be compact".
- Added 2026-12-01: hba-lib reaches this repository as a prebuilt library ("Prebuilt library"); "hbalib is external so treat it as such".
- Added 2026-12-01: no split cap: "The 100mb limit is strictly for github ... we can omit it".
- Added 2026-12-01: "amd files won't be archived": the client reads `mapdata/*.amd` loose.
- Added 2026-12-01: "We can rename it to data and keep it since it will be the source of truth"; "Once we have fully swapped to the data folder for everything, we can drop the old legacy setup in staged".
- Added 2026-12-01: "we can drop the uncompressed loading in favor of only using compressed format": the client reads assets only from the archives.
- Recorded in: HH-0609.
