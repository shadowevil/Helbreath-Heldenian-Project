# Runtime minimap, graphics menu fixes, new versioning, build layout and database generator

## 2026-03-04

### Added — Runtime Minimap Renderer
- New `minimap_renderer` class generates minimap textures dynamically from `m_tile[]` data at runtime, replacing static pre-rendered sprites from `telescope.pak`.
- LRU cache (3 slots) — re-entering a map reuses cached texture without regeneration.
- 4 discrete zoom levels (+/- keys): overview, 2/3, 1/3, 1/5 of full map.
- Player-following viewport with edge clamping.
- Entity marker system (blinking red dot for monster events, white dot for player).
- Compile-time switch `#define MINIMAP_DIALOG` in `GlobalDef.h` — original `DialogBox_GuideMap` untouched.

### Added — Shared Render Interface Extensions
- `ITexture`: render-target operations (`begin_render`, `end_render`, `set_view`, `reset_view`, `get_render_surface`, `clear`).
- `IRenderer`: `draw_texture_region` (texture blitting) and `draw_circle_filled` (marker primitive).
- SFMLEngine implementations using `sf::RenderTexture`, `sf::View`, `sf::CircleShape`.

### Changed
- `ConfigManager`: added `minimap_zoom_level` (persisted to `settings.json`).
- `Screen_OnGame`: owns `minimap_renderer` instance, generates on map load.
- `DialogBoxManager`: `#ifdef MINIMAP_DIALOG` switches between old/new minimap dialog registration.
- Zoom hotkeys (+/-): under `#ifdef MINIMAP_DIALOG`, cycle through 4 zoom levels via `ConfigManager`.

Fixed the graphics menu scrollbar so clicking it matches what is drawn, and brought the new smoothing toggles up to standard. Made image downscaling and texture loading safer, and the build is now warning-free. The backup, search and build tools work in this checkout again, including with newer Visual Studio, and the minimap helper scripts are fixed. The Claude docs moved into the project's docs folder.

Adopted the new versioning foundation: separate client, server and database release numbers, a Build ID derived from the source state instead of a hand-bumped counter, and a signed build proof so release servers only admit matching release clients. Test and production builds now refuse to build from uncommitted source, and the database tables are now kept as plain SQL files in the source tree.

Login now checks the protocol version, and release servers also check the Build ID and build proof, with a one-time clock-skew retry for players whose clock is off. Refused clients see the version-mismatch screen instead of hanging, and the game port only admits a player who has just passed the versioned enter-game step from the same address with the same password.

Build output moved out of the source folder into separate build and bin folders, the solution moved to the repository root, and a new deploy step assembles the playable game folder from the built files and the staged static files without touching accounts, logs or settings. The old hand-bumped version system was removed.

The game and map databases can now be generated from the SQL source folder; bans, admins and command permissions are carried over on every rebuild, and a database edited outside the generator is never silently overwritten.

Screen transitions are now 50% faster: every screen fade runs at 1.5x speed, set by one `transition_speed` constant in `game_mode_manager.h`.

The splash screen now also shows in Debug builds, and a left click skips it once it has been up for one second.

The client now ships one font, Wine's Tahoma replacement (LGPL 2.1, licence beside it in `fonts/`), and never uses a system font. The unused Arial, Segoe UI and Microsoft Tahoma copies are gone, and the client refuses to start with "Unable to load default font" if `fonts/wine_tahoma.ttf` is missing.

The world and the interface now draw separately: the game world still renders at 800x600 and is scaled to the window, while menus, dialogs, the HUD, fades, the cursor and the performance monitor draw directly at the window's resolution. Full-screen backgrounds follow the smooth-upscaling setting; other interface art stays sharp. Screenshots capture the full window. (First step of the world/screen split; text and floating names follow in later steps.)

Interface text is now drawn at the window's real resolution, so menus, dialogs and the HUD stay sharp at large window sizes; layout and line wrapping are unchanged. Names, chat bubbles and damage numbers over characters still use the old path until the next step.

New high-quality cursors: every cursor (pointer, sword, magic circles, gauntlets, hourglass, target brackets) is redrawn from new artwork stored at four times its in-game size, so it stays sharp up to 4K while keeping its old size and click point. If the new art is missing, the old cursor is used.

Names, chat bubbles and damage numbers over characters are now drawn after the world in screen space: they are sharp at any window size and always appear above spell effects and weather. The ground-item name stays under dialogs and the HUD. The HUD action bar is prepared to span the full world area when the world and interface areas differ.

In stretch mode on a window that is not 4:3, the world and the HUD action bar now fill the window while menus and dialogs keep a uniform, centred 4:3 scale. Mouse clicks are mapped separately for the interface, the world and the action bar, so clicks land where they point in each. Names and chat bubbles follow the stretched world. Letterbox mode and 4:3 windows (800x600, 1440x1080) behave exactly as before.

In that same widescreen stretch mode, the dimmed backgrounds behind pop-ups, the chat background, the top message bar and the performance monitor bar now reach both edges of the window instead of stopping at the centred 4:3 area.

Linux Debug builds of the client now behave like Windows Debug builds: they connect to a local server (127.0.0.1) instead of the public test server, skip the auto-update check, and enable the debug-only tools (tile grid, spell target overlay, frame profiling). Release builds are unchanged.

Groundwork for an agent bridge in Debug builds (HH-0035). Debug clients accept `--agent-bridge-port=N` (8891-8898, default 8891) and `--no-agent-bridge`. Linux now passes the whole command line to the game. None of this is compiled into Release.

The Debug client now runs the agent bridge (HH-0037). It listens on 127.0.0.1 only and answers `ping`, `get_state` and `screenshot`, which saves a PNG of the window into `build/screenshots/` under a 20 MB folder cap. Malformed or hostile input is refused without stalling the game.

The Debug agent bridge can now drive the client (HH-0038): mouse moves, clicks, wheel, keys, typing, setting text, held modifiers, waiting for a state, and a coordinate probe. Input goes through the same path as the real mouse and keyboard, one presented frame per step, and it is held during screen fades. Text typed into password fields never appears in replies or logs. The window-to-interface mapping now has one shared, exact implementation for both directions.

An MCP server for the Debug client is ported from Helbreath-SDL into `.claude/tools/agent_mcp/` and registered in `.mcp.json` (HH-0039). An agent can attach to a running Debug client to read its state, take screenshots and send input. Tools the client does not support yet stay hidden, and scanning for clients never takes over a client another session is driving.

The Debug agent bridge can list and click named controls (HH-0040): every interactive control on the 11 menu screens and overlays has a stable name (`login.ok`, `main_menu.login`, ...). Dialogs and the HUD are listed as windows, and clicks report what consumed them. Password fields report only that they are masked.

The Debug agent bridge keeps an event journal (HH-0041) covering:
- screen changes, dialogs and overlays opening and closing, and clicks;
- map changes and entering the game;
- packet ids and sizes, never their contents;
- chat lines, and client warnings and errors.

An agent can read it, follow it, or wait for a specific event. The MCP server's journal tools follow it.

The Debug agent bridge can act in the game world (HH-0042):
- list nearby entities;
- map a tile to the screen;
- walk to a tile (it refuses when a real click would, and stops on timeout);
- close windows (the HUD is protected);
- change the volume for the session without saving it.

In-world `get_state` and `probe_point` report HP, MP, level, target, tile and object. Every bridge command now rejects unknown arguments.

Fixed: in any text field, pressing Ctrl+A on an empty field and then typing no longer loses the first character (HH-0044). Character and account names typed that way used to lose their first letter.

The corner minimap now uses Helbreath-SDL's detailed minimap art for the 47 outdoor maps, in three zoom levels: the whole map, a mid view, and a close view that follows the player (HH-0045).
- Step between them with + and - or the mouse wheel over the minimap; the level is remembered.
- The Map Zoom option in the system menu switches between the whole map and the mid view.
- Building names on hover, double-click to walk, the monster alert and the transparency option all still work.
- Maps without art, such as building interiors, show no minimap, and clicks in that corner reach the world.
- The images ship as high-quality JPGs (29 MB), and the old telescope minimap art is no longer loaded.

Fixed: using the Map item crashed the game server (HH-0046). The Map now works as in the original game:
- double-clicking it opens the map at once, with no need for free hands or a target click;
- elsewhere it says there is no map for the area;
- it can be used again straight away.

A tool without a linked skill can no longer reach the skill code on the server.

New tool `tools/parchment_map/make_parchment.py` draws a parchment map in the style of the original Map item maps for any map file, with no text. It works on newly generated maps too (HH-0047). The project skill `parchment-map` explains how to use it. The game does not use the generated maps yet.

The Map item now shows a high-quality parchment map, built in the game from a map kit, for all 79 maps, interiors included (HH-0048).
- **What it shows:** the user's parchment paper, the map's ink, and icons for buildings, monster areas, portals, dungeon entrances, barrack stairs and exits.
- **Where it works:** it also opens on maps the server has no map for.
- **Maps without a kit** still show the old map picture.
- **New tool:** `tools/parchment_map/build_kit.py` rebuilds the kit.
- **Creatures:** each monster area shows up to three of the creatures that spawn there, standing and facing south-east, in place of the sword (HH-0050). The kit has 48 creatures; 22 structures, guards and summons were left out at the user's request (HH-0049). Areas with no creature art, such as the barracks training dummies, keep the sword.
- **Layout:** the stairs icons are a third smaller, and map icons no longer overlap (HH-0051). An icon that would touch another is moved to the nearest free spot instead of being dropped. Across the 79 maps 17 icons moved and none were dropped; the old layout dropped 3.

The corner minimap now has two zoom levels, the whole map and the mid view. The close view was dropped because the parchment map takes its place (d-033).

The client now ships Liberation Serif (regular, bold, italic, bold italic) in `fonts/`, the open-licence counterpart to Times New Roman with identical letter widths, beside Wine Tahoma (HH-0053). No screen uses it yet.

Every sprite `.pak` (361 files) is now also extracted beside itself into a folder of the same name, holding `manifest.json` (every header field, sprite, frame and pivot) and the sprite images exactly as stored (HH-0052). `sprites/index.json` lists every asset by the name the client loads. New tool `.claude/tools/scripts/pak_extract.py` rebuilds each pak from its folder and byte-compares it (361 of 361 identical); it never overwrites an existing folder. The client still loads the paks until the folder loader lands (HH-0056).

The game and its tools no longer use `.pak` files (HH-0055).
- **Client (HH-0056):** sprites load from the sprite folders through `sprites/index.json` and each folder's `manifest.json`. There are no directory scans, and textures still load on first draw. An image that can't be read logs one warning and is not retried. A missing or broken `index.json` logs one warning at startup. Unsafe paths in the data are refused. `PAK.h` and every pak name in the code are gone. In the item sprite metadata, `pak_file` is now `sprite_folder`, and `pak_index_start`/`pak_index_end` are now `sprite_index_start`/`sprite_index_end`. The sprite-font test screen now loads its fonts from the right folder.
- **Startup:** loading the manifests makes the loading screen slower in Debug, about 4.3 s against 0.64 s with paks. This is accepted until the new asset system lands.
- **Tools (HH-0057):**
  - **Folders:** the map kit builder, the map renderer, the asset builder and the display_id_manager tools read the folders through one shared reader, `tools/sprite_folder/sprite_folder.py`. The map kit still rebuilds byte-for-byte.
  - **Renamed:** the item and minimap generators now write folders, as `sprite_generator.py` and `build_minimap_sprites.py`. When they rewrite a folder they list leftover image files and never delete them.
  - **Removed:** the pak-only tools, both `paklib.py` copies, `pak_to_png.py`, `pak_extract.py` and `fetch_korea_2024.py`.
- **Files (HH-0058):** all 361 `.pak` files are removed, each only after its folder rebuilt it byte-for-byte. Deploy removes the deployed copies. The unused prebuilt libraries in `sources/dependencies/client/libs/` are removed too.

New dialog and button kit (HH-0054). It is built from the user's `panel_building.png` and `button_panel.png` sheets.
- **Kit:** `staged/client/sprites/panelkit/` holds one atlas (83 pieces) and a json with the recipes. It covers every background, border, corner, bevel and bevel circle, plus flourishes, the scrollbar and the buttons. The json also holds the text effects as draw lists, including the wide-button labels: Liberation Serif 14 px with a darker bold layer underneath and an 80% shadow.
- **Tool:** `tools/panel_kit/build_panel_kit.py` rebuilds the kit, and `--check` confirms it is unchanged. `compose.py` previews panels.
- **Plans:** the client plans are `.claude/design/plans/panel-kit-runtime.md` and `hud-kit-runtime.md` (HH-0059 to HH-0068).
- **In the game:** nothing draws with the kit yet.

The game's text buttons now draw from the new dialog and button kit (HH-0060 to HH-0062). This covers the menu screens, the overlays and the dialogs, in normal and yellow hover states, and clicks behave as before.
- **Renderer:** it can load crisp textures, tint and additively blend texture draws, and mirror pieces. Text can be drawn in extra fonts at exact pixel sizes, with letter spacing.
- **Kit classes:** the new `panel_kit` classes in the client give preset button layouts, where the caller supplies only text and position, plus custom buttons. They also give preset or custom dialog frames that each dialog fills with its own layout.
- **CControls:** the kit only draws, and CControls keeps all behaviour through its existing render hook.
- **Kit text:** it is always smoothed. The Antialias Font option still controls all other text.
- **Missing kit:** the client falls back to the old button sprites.

The character dialog now draws from the kit (HH-0063). It has the red title, both headings with flourishes centred on the text, the label and value fields, the slot rings and the kit buttons, all at their original positions. Clicks behave as before. Kit headings no longer stack their shadow twice, so they read sharper. The kit text styles accept per-style smoothing settings, though none needed changing. With no kit, the dialog uses the old sprite.

The chat history dialog now draws from the kit (HH-0064). It has the "History" title with flourishes, an inset text area and the kit scrollbar. The scrollbar's click and drag area matches the drawn groove, so the thumb stays under the cursor. Dragging the thumb and both dialogs is checked in game. The dialogs share one transparency helper.

The system menu now draws from the kit (HH-0065). That covers the frame, title, value boxes, slider grooves and thumbs, and the graphics scrollbar, whose click area matches what is drawn.
- **Titles:** dialog titles sit at the original heights again (History was 4 px high).
- **Flourishes:** they default to black like the original, and a dialog can override their colour and blend. The character heading keeps its warm look.
- **Text shadows:** they now land the same distance from the text on every line and every letter. The offset is applied in whole screen pixels after the text position is rounded, separately for each axis. Before, chat history lines got a 1 px or 2 px shadow depending on where they fell at the 1.6x interface scale.

The HUD action bar now draws from the new art (HH-0068).
- **Gauges:** each one draws its trough, then the fill cut straight at the value, then the glass caps on top. HP, MP, SP and EXP empty toward the left, and hunger empties from the top.
- **Other parts:** the orb, its socket and the peace-mode hover come from the new art. The menu buttons have normal and hover states.
- **Behaviour:** clicks, tooltips and values are unchanged, and the old sprites are used if the kit is missing.
- **Tool:** `tools/panel_kit/build_hud_kit.py` builds `staged/client/sprites/hudkit/`.

Six small message boxes now draw their frame from the kit (HH-0066, batch 1): item drop, drop amount, resurrect, confirm exchange, fishing and the NPC action prompt.
- **Look:** a cloth fill, light wood border and gold corners, the closest match to the old backgrounds. The old sprite is used if the kit is missing.
- **Behaviour:** click areas, text and buttons are unchanged.
- **HUD:** two small cleanups in the action bar code, with no change in behaviour.

The magic dialog's engraved hexagram-in-a-ring is back as a transparent kit piece (HH-0071). It was redrawn from the original art at 50% opacity, and `tools/panel_kit/magic_circle.py` generates it into the panel kit as `magic_circle`. The client does not draw it yet.

The skill and magic dialogs now draw plain kit frames (HH-0066, batch 2), and the magic dialog draws the engraved circle behind its list (HH-0071).
- **Skill dialog:** the portrait is gone, and the scrollbar uses the kit's groove and thumb over the same travel as before.
- **Kit:** a new `piece()` call draws one named kit frame at its own size and skips it if the kit lacks it.

The shop, sell list, sell-or-repair, repair-all and warehouse dialogs now draw plain kit frames with silver-ball corners, the red title and the kit scrollbar (HH-0066, batch 3). Two shared helpers, `draw_shop_frame` and `draw_shop_scrollbar`, replace the repeated sprite draws, and the old sprites stay as the fallback.

The tester menu draws a kit frame and the standard red title with black flourishes on every page, and its level readout uses the standard font (HH-0072).

The magic shop, NPC talk, text, quest, help, party and shutdown-notice dialogs now draw plain kit frames, without their old pictures (HH-0066, batch 4).
- **Shared code:** every tall dialog uses `draw_tall_frame` and `draw_tall_scrollbar`, and the repeated title colour and panel sizes are now shared constants.
- **NPC talk:** the kit version shows a working scrollbar thumb, where the original drew only the track.

The city hall, command hall, crusade job and both guild dialogs now draw plain kit frames through the shared tall-frame helper (HH-0066, batch 5). Crusade job was not seen in game; it only opens for a citizen.

The level-up and majestic stat dialogs, item upgrade and manufacture now draw plain kit frames (HH-0066, batch 6). Manufacture loses its hammer picture, and the stat dialogs keep their stat-table sprite on top for now.

The magic circle is fainter: 35% opacity instead of 50%, so it no longer competes with the text over it (HH-0071 follow-up).

The commander, constructor and soldier crusade dialogs and change-password now draw kit frames (HH-0066, batch 7). Change-password gets kit input boxes and loses its axe picture.
- **Wider panel:** tall dialogs without a scrollbar, the tester menu included, use a 225 px panel like the originals. The six scrollbar dialogs keep 220.
- **Titles:** all kit titles come from one table through `find_title()`.

The magic shop draws the magic circle behind its spell list, centred where its old hexagram was (HH-0075).

The item creator draws a kit frame and the standard titles "Create Item" and "Configure Item", with no portrait (HH-0076).

The warning box, the shutdown notice and the eight connection and status popups now share one kit notice frame, without the ruined-city picture (HH-0066, batch 8). That finishes the dialog conversion; alchemy and crafting keep their cauldron art.

The panel and HUD kits are now required: the client loads them first and stops with an error if either is missing, and every old-art fallback is gone (HH-0067). The old title strips, the old HUD icon bar, the old Game1 frames and the retired minimap art are deleted; their sheet entries stay as empty placeholders so no other sprite moves. Unused frames inside sheets that are still partly used are listed in HH-0079 for later removal.

Copperplate CC Bold (SIL OFL 1.1, a free revival of Copperplate Gothic) now ships with the client fonts, unmodified, with its licence (HH-0081). Nothing draws with it yet.

The connection, login-result and status popups, the warning box and the shutdown notice now draw their headings in the kit title font instead of the old bitmap font (HH-0077).

The main menu and loading screen use the new 1920x1080 art (HH-0082). Wide screens show the whole picture, and 4:3 shows its centre. The menu buttons always sit on their plates, with black labels that turn gold on hover, placed where the original buttons were. "Loading Data ..." is now drawn from Liberation Serif, rendered once at load, and stays on screen even on ultra-wide displays. The magic-circle numerals and HUD digits now come from a 4x high-resolution sheet with refitted frames, so no glyph is clipped (HH-0083). A sprite can now declare an `art_scale` in its manifest to ship art at a higher resolution than it is drawn. The replaced sprites are archived under `working/archive/`.

The spell name a caster shouts now looks as it did in 3.82: dark red in the default font, drawn twice one pixel apart, with no shadow (HH-0084).

The create-account screen uses the new wide art (HH-0087). The form sits on the stone tablet with kit input fields and kit buttons, under a parchment "New Account" title with a soft dark glow. Validation, the per-field help text, tab and enter, Create, Clear and Cancel work as before. Every front-end screen except the splash now shows two lines at the bottom: "Copyright © 2004 Siementech Co., Ltd" and "Recreation © 2026 The Heldenian Project - open source" (HH-0088). The splash no longer shows the version number. Text that is rendered once and then reused now reads UTF-8, so the © sign draws correctly on Windows and Linux.

The login screen is recreated on the new wide art (HH-0089). The original login panel sits where it always did and fades in after half a second. Its labels are gold small caps in Copperplate CC Bold with the game's classic black drop shadow, and the fields are kit input boxes. Connect and Cancel get a soft additive white glow on hover; Connect only glows once both fields are valid, as before. Text and glows are rebuilt only after a window resize settles.

The shop's +/- buttons, the manufacture dialog's round arrow buttons and slot rings, and the skill list's small arrows now come from the panel kit, so the old game_dialogs sheet 001 is retired and archived (HH-0091). Horizontal slider knobs, such as the System Menu volume sliders, are now the kit's framed down-arrow box.

The old text buttons in dialogs and login overlays are now drawn from the panel kit instead of game_dialogs sheet 010, and their sizes come from fixed constants rather than the sheet (HH-0097). The sheet still loads for the character-select screen's banner and cards and the create-character header while those are retired.

The character-select and create-character screens no longer draw a second copy of their "Character List" and "Create New Character" banners over the background, which already shows them (HH-0097).

The HD numeral glyphs on sprite font sheet 002 are cleaned up: the stray mark on the 3 is gone, and the 6, 7 and 9 are tidier. The previous sheet is archived.

The action bar now draws from the user's HD upscale of the HUD art at every screen size, so it stays sharp on large windows while still covering the same 800 game pixels (HH-0100). The old low-resolution HUD kit is archived. The bar is also split: the health, mana and stamina tubes and the info display sit at the left edge, the combat orb and menu buttons at the right edge, and the space is in the middle.

On the action bar, the stamina bar and info panel move 8 pixels right, and the hunger tube now sits centred between the health/mana tubes and the info panel (HH-0102).

The exit screen is recreated on the user's new HD art (HH-0103). The message panel fades in where the original sat. Its four original lines are drawn in gold Liberation Serif Bold with the classic black drop shadow. The version-mismatch screen uses the same new backdrop.

The guide map's monster-event marker now shows the map kit's creature icon (HH-0101). The map dialog draws only from the map kit, and the old newmaps fallback is gone (HH-0105). The mouse cursor draws only from its HD art, and the old sheet-008 fallback is gone (HH-0106).

The splash screen shows the user's new HD Helbreath logo on black (HH-0107). The credits roll is unchanged, and the old splash image is archived.

Sprite font 003 is replaced by the three TrueType recreations, Deathblow, Woundcut and Scratchmark (HH-0090). Damage numbers, "Critical!", "Poisoned" and the map coordinates now draw from them. At 1x they are drawn as crisp pixel masks with the original spacing and baselines, and at larger UI scales they render sharp at full size. The old sheet is archived. Spell-cast shouts such as "Recall!" are now centred over the caster (HH-0104).

The client no longer loads the retired monster, newmaps, old exit-screen and old cursor sprite sheets. Their images are archived, and the folders and sheets are removed from the game data (HH-0101, HH-0103, HH-0105, HH-0106). The parchment-map tool now reads the old newmaps from the archive.

The character selection screen uses the user's new HD art (HH-0108). The four character cards are full size, grey normally and gold when selected. The help, account and footer boxes from the original are recreated on the HD panel, with the text and buttons scaled to fit them. The old background is archived.

The character-select buttons' labels are larger, 18 px instead of 14, closer to the original's (HH-0109). Small panel buttons such as Ok and Cancel are unchanged. The panel-kit builder now reads its art from the HD folder.

The client no longer loads the old button and character-card sheet (game_dialogs sprite 10). Its buttons come from the panel kit and its cards from the HD character select screen, so nothing drew from it (HH-0099). The sheet is archived.

The item-upgrade dialog's item slot is drawn from the panel kit instead of the old game_dialogs sheet 002, which is archived (HH-0093).

The level-up and majestic stat dialogs draw their stat table and +/- buttons from the panel kit, and the value boxes widen when a number is too long to fit (HH-0094). The change-password and notice overlays keep their old sizes without reading the old sheet. The old game_dialogs sheet 003 is archived.

A widened stat value box now shows its number at the same height as the other boxes, not pressed against the top (HH-0111).

The Character Info dialog centres every value in its box, across and up-down (HH-0112).

The login screen shows the new HELBREATH / The Heldenian Project logo from the updated art (HH-0113).

The panel kit has left and right square arrow buttons for dropdowns (HH-0115), and the UI controls gain a dropdown and a check box (HH-0116). Nothing uses them yet; the system menu rebuild will.

Display settings now go through the graphics layer: one window mode (windowed, borderless or exclusive fullscreen), resolution and refresh lists in every aspect up to the desktop size, and a real refresh rate in exclusive fullscreen on Windows (on Linux, exclusive becomes borderless). Saved settings move to the new keys on first start, and the saved window mode is now applied at start-up (HH-0117).

The Create New Character screen is rebuilt on the new HD art, keeping the original layout, with its own arrow and +/- buttons and the stat-points-left line shown (HH-0122).

The System Menu is rebuilt: a tab column (General for information, Graphics, Audio, Gameplay) with Log Out at its foot, dropdowns and check boxes. Window mode, resolution, refresh rate and aspect are held until Apply, then a "Keep these display settings?" popup reverts them after 15 seconds unless kept; leaving the game or changing maps reverts an unconfirmed change (HH-0118, HH-0119).

Alt-Enter switches between windowed and the last fullscreen mode on every screen (HH-0120). The Linux build and behaviour are checked (HH-0121).

A UI button hidden or disabled mid-click no longer fires on a later click (HH-0123).

The trade window frame is drawn from the panel kit at the same size and position, with the standard inset in its two panels; the old baked frame is retired (HH-0098). Each side is an inset holding a name inset and four slot-column insets.

No bitmap fonts remain (d-039): the interface fonts draw from Black Chancery (digits on the baseline) and AvQest (HH-0080), and the HP / MP / SP numbers from Wine Tahoma, fake bold at 85% opacity with no shadow (HH-0128). System Menu category headings are red over a 1 px black shadow (HH-0124).

Widescreen: the guide map docks to the window edge (HH-0125), and the action bar stretches only its background while its controls keep their shape and follow the window edges (HH-0126). Status lines, chat, the chat input, the FPS bar text and HUD tooltips hug the window edges, and dialogs can be moved anywhere in the window; one left outside the 4:3 area is pulled back into reach when the window narrows (HH-0127). A dragged dialog can hide up to 75% past any window edge and stops there with a quarter showing (HH-0129).

Action system overhaul begins (HH-0130): every action's timing now comes from one shared table read by client and server, with the same numbers as before, so nothing plays differently yet (HH-0131).

The client keeps the server's time: it syncs every second until settled, then every 30 seconds, and counts on its own in between. The System Menu's General tab shows the local date and time with seconds and the server time in UTC (HH-0137, HH-0138). Client and server must both be updated (protocol 2).

Smoother map scrolling, first round (HH-0141): real vsync with a frame-cap fallback, and vsync is on by default (d-047). The map's tiles stay loaded, and an entity's motion resets when it leaves a tile.

The status buttons (Level Up!, Restart, Tester) are right-aligned and listed in the order they appeared, newest at the bottom, with a glow that pulses smoothly up and down (HH-0152).

Dialog text is easier to read and the same everywhere (d-046, HH-0151): labels are cream, values and body text white, the selected or hovered item yellow, unavailable items tan, warnings salmon and good news light green, all with the classic black drop shadow. Headings and titles stay red.

Network packets are now received on their own thread (HH-0150). Each packet is stamped when it arrives, so the ping shown on a local server reads about 1 ms instead of 15-16 ms; most of that drop is the measurement no longer counting the wait for the next frame, and packets are still handled once per frame. Writes no longer stall after the socket is briefly full (client and server login sockets). A malformed packet size or an invalid server address now shows Connection Lost at once.

Action overhaul, server side begins (HH-0132): every player motion goes through one server pipeline with a per-player action timer on the server clock. A request that comes too early is refused on its own (the player snaps back) instead of disconnecting them; only sustained abuse disconnects. Timings and feel are unchanged.

If the desktop resolution changes while the game is open (for example over Remote Desktop), the window now fits itself to the new screen: a windowed game shrinks to the largest size that fits (for that session; the saved size is kept), and borderless fullscreen follows the new desktop (HH-0154).

The HP / MP / SP numbers use Wine's real bold Tahoma (shipped beside the regular face, LGPL 2.1) instead of a fake bold that split into two copies at higher resolutions.

Knockback steps are only accepted after the server knocked the player back (one per knockback, within 5 seconds, in a matching direction); walking into walls now costs a little of the movement budget; a run with no stamina moves as a walk (HH-0153).

Server internals (HH-0132): every player HP change now goes through one function, actions announce typed events (started, moved, hit, damaged, killed, interrupted) that other systems listen to, and player motion is broadcast from one place. Gameplay is unchanged.

Smoother map scrolling, round 2 (HH-0141): when the window is larger than the game's base size the world is drawn at twice the resolution, so the camera and walking characters move in half-pixel steps instead of uneven whole-pixel jumps, with names kept crisp. The vsync fallback no longer misfires on screen changes, faster monitors or Linux, and can lift again. Sprites stay loaded for 5 minutes after last use, within a 512 MB video-memory budget, so returning to an area no longer hitches.

The server now links the Schemata database library and opens four new SQLite databases (gamedata, player, world, logistics) in game/server/db at start; nothing uses them yet and the existing stores are unchanged (HH-0143).

Action overhaul, client side (HH-0133): one place decides what a click does, and the client's action timer unlocks from the shared timing table instead of the animation, so client and server always agree. Walking and running speeds are unchanged in every haste and frozen combination; walking right after a swing, cast or dash now waits a short 100 ms, so animations are not cut off. A player revived in place can act straight away.

Server settings moved to JSON (HH-0145): `server.json` ships the commented defaults and a server's own changes go in `server.local.json`, which deploy never touches. Every key is checked for type and range at start; a bad or unknown local key stops the server with a clear message (exit 78) instead of running on a wrong value, and `reload config` keeps the running settings when the file is refused. The old `server_config.json` is imported once into `server.local.json` and then no longer read. The crusade and apocalypse schedules now come from `server.json` (`events.*`) instead of the database, the login notice texts stay as files under `notices/`, and `character.starting_luck` now takes effect. `max_level` is limited to 998, the most the experience table holds.

Animations come from data (HH-0140, round 1): player and monster frame counts and timings now load from `contents/animations.json` instead of a table compiled into the client, with the old values built in as a fallback. Animations play at their exact listed speed at any frame rate (before, at 60 Hz each frame ran slightly long), and walking and running hold their last frame briefly so consecutive steps flow without a standing pose. Every one of the 1800 timing values is unchanged from 3.82.

The Direction-Bow hits each target on its line once per arrow (HH-0139). Its main target could be hit up to 8 times by one arrow, and anything standing just past the aim point up to 7 times; the second repeat was also in the original 3.82.

Tools follow the new server config (HH-0158): the drop manager, drop snapshot/restore scripts, experience-curve tool and test driver read `server.json` with `server.local.json` over it, and the drop tools save only changed rates into `server.local.json`, refusing values the server would reject. The restore scripts now reset gold and secondary drop rates to 1.0 (the old 3500 and 400 were from a retired scale). The one-time `setup_gamedata.py` migration script is retired.

Animation sounds and effects come from data (HH-0140, round 2): footsteps, swings, hits, casts, glare and angel stars and the other per-frame sounds and effects now load as frame events from `contents/animations.json` (with the 3.82 set built in), and frames skipped by a slow update still play theirs. Male and female characters keep their own critical, damage and dying sounds.

The server no longer crashes when it shuts down (HH-0155): monsters were deleted twice on the way out, which segfaulted on Linux and gave an access violation on Windows. Both now exit cleanly.

Smoothness round 3 (HH-0141): the vsync fallback no longer switches on and off on 144 Hz monitors and stays put after a few tries, a screen refresh that waits now counts as proof that vsync works, thin HD lines no longer shimmer at window scales under 2x with smoothing off, and chat bubbles stay lined up with the name above a walking monster or player.

Server internals, action overhaul P4 begins (HH-0135): monster health changes go through the same single function as players, and monster moves and attacks enter the shared action pipeline. Gameplay is unchanged.

A character that dies while logged out now logs back in alive with 30 HP, as in 3.82, instead of standing at 0 HP with a Restart that did nothing (HH-0160). The 30 HP save rule was lost when saves moved to SQLite in January.

Server internals, action overhaul P4 continues (HH-0135): timed effects (freeze and hold release, buff and spell expiry, crusade meteors) run on a new scheduler instead of a 60000-slot scan; effects that end in the same second now run in the order they started. Gameplay is otherwise unchanged.

Server internals, action overhaul P4 (HH-0135): the attack and magic handlers are split into small stages, and monster knockback goes through the shared pipeline. Gameplay is unchanged.

Server clean-ups (HH-0159, HH-0157, HH-0156): the restart path clears monster, client and map slots properly, the unused event-schedule loaders are gone, and `Server --write-config-template <path>` with `sources/build_tools/check_server_template.py` checks that `server.json` matches the server's built-in template.

Server internals, world database phase 1 (HH-0144): the server now builds `db/world.db` from a seed migration that deploy ships to `migrations/world/`, holding the same game content as gamedata.db and mapinfo.db (41 tables, 5833 rows compared identical by `sources/database/compare_world.py`). The game still reads its content from the old files; switching over is a later step. Gameplay is unchanged.

Server internals, world database (HH-0144): when the server is switched to read its game content from `db/world.db`, it now reads through the same database connection the server already holds, instead of opening a second read-only one. The switch is still off, so content comes from gamedata.db and mapinfo.db as before. Gameplay is unchanged.

Server internals, world database cut over (HH-0144): the server now loads all game content from `db/world.db` only and no longer opens `mapinfo.db`; the old read path and its switch are removed. A missing or empty `migrations/world/` folder now stops the server at start with a clear message. gamedata.db keeps only formulas, operator tables and the event schedule. Gameplay is unchanged.

Black Chancery text keeps its 3.82 look (HH-0161, d-048): spell names in the Magic dialog and magic shop, and the Black Chancery buttons and labels in Exchange, Manufacture, Fishing, Crusade, NPC talk, Slates and the HUD, draw in the colours English 3.82 used, with its brighter copy one pixel to the right instead of the black drop shadow.

UI text shadows stay even at scaled windows (HH-0162): text and its drop shadow were snapped to the screen grid separately, so at window sizes like 1366x768 some lines got a 2 px shadow and others 1 px. The shadow and the panel-kit copies now keep a fixed whole-pixel offset from the text, so every line matches and text stays sharp.

The spell shout over the head is back to its 3.82 look (HH-0163): the large red sprite-style font with its shadow, as English 3.82 drew it, instead of the smaller default font.

The spell shout over the head sits at its 3.82 height again (HH-0163): it starts 65 px above the character and rises 10 px, instead of starting 10 px lower.

Text above heads sits where 3.82 put it (HH-0164): chat, damage numbers, skill gains, "Level up!" and the spell shout use the 3.82 height (65 px above the character), rise and timing for their kind, including the 1 px settle after the rise and the 650 ms delay on skill gains.

The manufacture dialog no longer crashes when its recipe slot empties while it is open (HH-0073): the waiting, in-progress and done views go back to the recipe list instead, and recipes past the 127th can be opened.

The client's debug console shows coloured log lines without raw escape codes, however the client was started (HH-0078): it writes to its own console directly, and drops the colour codes when that console cannot show them.

Server formulas now live in plain files (HH-0144): the 14 level, stat and regen formulas load from `formulas/level.json`, `stats.json` and `regen.json` beside the server instead of gamedata.db. A bad file stops the server at startup, and `reload formulas` refuses it and keeps the current formulas. The old formulas table is gone from gamedata.db, so gamedata.db is rebuilt on the next deploy; the exp-curve tool reads `level.json` too.

The magic dialogs' circle strip and I-X highlights have their own sheet (HH-0085): they moved unchanged from the old sprite font file to `interface/magic_numerals`, and the client no longer loads `sprite_fonts`.

Four unused frames are cleared from the crusade and inventory dialog sheets (HH-0079), with no frame renumbered; the original sheets are archived.

The unspent points value in the level-up and majestic dialogs sits centred in its box (HH-0166) instead of on its left edge.

A client missing one of its sprite folders now names the folder in the log and shows an error, then quits (HH-0167), instead of hanging on a crash dialog at startup.

War state moved into the server's gamedata database (HH-0147): the crusade, apocalypse and Heldenian war numbers and winners are saved in `db/gamedata.db`, which the server rebuilds when it is missing, instead of in text files. Existing war files are imported once at the first boot. The last Heldenian winner now survives a restart, as it did in 3.82; an old file-format bug had dropped it.

A normal Direction-Bow shot uses one arrow, as in 3.82 (HH-0165): before, only critical shots used arrows. Every shot hits the aimed tile once with its arrow; the tiles along the way are hit without using arrows.

Walking and running no longer drift behind (HH-0141, HH-0140): each step's slide now ends where the step timeline says, so the drawn character keeps up with its real tile (before, it fell about 1.7 tiles behind after 30 run steps at 60 Hz and froze for a frame at every step), with the 3.82 step timing unchanged.

Testing builds: the frame trace can follow one chosen creature or player and record how it is drawn each frame (HH-0141), to measure how smoothly other entities move.

The Direction-Bow reaches as far as in 3.82 (HH-0168): its line now runs 11 tiles from the shooter instead of 2 to 9, and a critical shot also hits the four tiles beside each step, as 3.82 does. Each creature is hit at most once per shot, and the shooter never hits themself.

Chat and the audit logs moved into the server's logistics database (HH-0148): delivered chat and the trade, shop, bank, drops, crafting, upgrades, commands and security channels are written to `db/logistics.db` about once a second instead of separate log files, and rows older than `logistics.retention_days` (default 7) are purged. An audit line that cannot reach the database is written to `server.log` instead, never dropped. The `showchat` console command prints the latest chat lines from the database.

The Character Info dialog is 10% wider (HH-0172): the extra room goes to the right-hand value boxes, so long values such as Next EXP and Max.Load fit, and the stat columns and buttons spread evenly across the new width.

Other players and creatures move smoothly between tiles (HH-0141, HH-0140): each step carries on from where the last one was drawn instead of restarting a tile back, bunched steps catch up evenly instead of jumping, and a creature crosses a tile in the time its own walk animation takes, as in 3.82, so rabbits and the like no longer slide in their standing pose.

Testing builds: the client takes `--login-host=`, `--login-port=` and `--game-port=` to connect to a test server on other ports (HH-0169); without them nothing changes.

Interface text is easier to read at every window size (HH-0170): it uses regular Tahoma with a light 0.5 px bold, drawn at the window's own resolution with the font size fitted to the same space rather than scaled as an image. Panels, the HUD and other scaled interface art are now smoothed instead of nearest-neighbour scaled. The top status bar keeps the thin Tahoma, and the HP, MP and SP numbers keep their bold face. The Antialias Font and Antialias Buffer options are gone.

The HP, MP and SP numbers sit centred up and down in their gauges at every UI scale (HH-0171).

The HUD button tooltips (System Menu and the others) stay inside the window at every UI scale (HH-0174).

Moving characters and creatures are drawn at the time the frame is expected on screen rather than when it was prepared (HH-0140), so with vsync or a frame cap each frame moves them by an even amount; a step now starts exactly where the last one ended.

Testing builds: an animation tuning view (HH-0140) holds one creature on its own clock to play any action at 1/2, 1/4 or 1/8 speed, pause, step to a frame and reload the animation timings live, through the agent bridge (anim_tune). Release builds are unchanged.

All player data now lives in one server database, db/player.db (HH-0146): accounts, characters, items, bank, skills, magic and block lists moved out of the one-file-per-account store, and admins, command permissions and the ban list moved out of gamedata.db. The unused event schedule table is gone (HH-0157). Character names are now unique regardless of case. A character can only be deleted or loaded by its own account, and a failed character creation leaves nothing behind. The database release is now 0.1.0-alpha. sources/database/import_player_db.py imports an existing server with a full verify.

Server internals (HH-0149): the legacy gamedata/mapinfo database gate, the old game-config writers and the schema-header generator are removed; nothing called them since content moved to world.db and players to player.db. Gameplay is unchanged.

Testing builds: the system menu has an Animation tab (HH-0140) to drive the animation tuning view: pick a creature, action, facing and speed, pause, loop, step frames, reload the timings and release. Release builds keep the four usual tabs.

Server internals (HH-0149): player database statements now free themselves, and a few database updates that ignored a failed parameter bind (level and stat caps, command permissions) now skip the write instead of saving an empty value. Gameplay is unchanged.

Server internals (HH-0149): the admin, command-permission and ban-list store is tidied (project style, simpler transactions, an unused save removed). Behaviour is unchanged.

The manufacture dialog no longer reads outside the inventory after a successful build (HH-0073): the built item's type the server sends is kept on its own instead of in the slot field, and the result line compares it with the material type, as 3.82 does. Testing builds: a manufacture_test bridge command forces the dialog's states.

The client loads the manufacture recipes at startup, as 3.82 did (HH-0179), so the recipe list is no longer empty; it shows an error and stops if contents/bitemcfg.txt is missing or broken. Recipe item names still need matching to the item list (HH-0181) before manufacturing works.

Fixed a server crash when a client timed out (HH-0178): a cancelled network read or write could finish after its connection was freed. Sockets are now kept alive by their pending operations, closed on their own network thread, and an error from an old connection can no longer remove the player who took its slot.

Testing builds: a dialog_test bridge command opens the item-upgrade, majestic, level-up, crusade and manufacture dialogs in set states for screenshots (HH-0092). The old game_dialogs sheets are fully retired for the panel kit.

Server internals (HH-0149): the player, world and map stores moved to sources/server/db/ as player_store, world_loaders and map_loaders, with snake_case function names. Behaviour is unchanged.

Server internals (HH-0149): map_loaders reformatted to the project brace style and 13 unused locals removed from player_store. No behaviour change.

Manufacturing works again (HH-0181): the client recipe file is generated from the server's recipe table (sources/build_tools/gen_client_recipes.py) with item ids, and the client matches ingredients by id as the server does, so recipes show their real names and can be built. The unused sprite columns are gone, and three recipes now read their correct maximum skill.

The manufacture result for a material shows its purity as a number again (HH-0182), as 3.82 did, instead of a stray letter.

A manufactured weapon's completion reads as 3.82 showed it (HH-0184): a -100 result shows 0% instead of 216%. The client now decodes the value as signed, as 3.82 did.

A character's creation date is kept when it is saved (HH-0175); before this, every save overwrote it with the save time.

Database source (HH-0149): the old per-table schema dumps are gone; the world content's source is the `.data.sql` sidecars plus world/tables.txt, and 0001 is generated from them. build_databases.py extracts a world.db edit or keeps a hand edit, refuses when both changed, when world.db predates the current 0001, or when world.db is TEST/PROD or open, and checks everything before writing anything; a failed write restores what it had written. `--dry-run` prints the exact plan.

Tools (HH-0149): the world editing tools under tools/ open world.db through tools/world_db.py (HB_WORLD_DB, else the server's configured path) instead of the retired gamedata.db/MapInfo.db, and a wrong path is an error, never a new empty database. The port fixed the creation-item tool's durability column, the item rename tool's gender column, an emoji that crashed the drops scripts on this console, and removed table-structure changes the tools made themselves.

A connection that closes before logging in no longer runs a character save (HH-0176), which logged foreign-key errors.

Client internals (HH-0184 follow-up): the manufacture result value is held as an int, so a -100 result cannot read as 156 on platforms where char is unsigned. No visible change.

Database docs (HH-0149): sources/database/README.md, the versioning, architecture and build docs, and CLAUDE.md describe world.db and player.db and the sidecar-plus-build_databases.py workflow; the seed scripts write through a temp file in the same folder.

A character whose items, bank, equipment, magic or skills fail to read is no longer let in with that part empty (HH-0186): the login is refused and nothing is saved, so a later save cannot wipe the real rows.

Agent tooling (HH-0183): hb_driver's position-write reads and writes the SQLite player.db (no more mysql.exe), snapshots the file it writes with sqlite's backup API (.claude/tools/db_snapshot.py), and refuses while the server holds the database; the write runs under an exclusive lock and rolls back unless exactly one row changed. A real logout proof is still missing (HH-0188).

Security (HH-0187): one init-data request from a connection that never logged in crashed the game server (a map read at junk coordinates); the server now refuses it, logs a rate-limited security warning and drops the connection.

Agent tooling (HH-0188): hb_driver's position-write no longer needs a logout proof from server log lines the SQLite server does not write; it needs the server stopped (the database closed), and its update only lands if the row still holds the position it read.

Security (HH-0189): the Heldenian teleport request copied the packet's NPC name into a fixed stack buffer with no length limit, before any check, so one over-long packet from any connection overwrote the stack. The name is now read with a bound, and a connection with no loaded character is refused and logged.

A character save updates the character row in place (HH-0185) instead of deleting and re-inserting it, so the delete no longer cascades through every table that references the character.

Server internals (HH-0180): each queued client message carries its connection's id, and a message from a connection that has since been replaced in its slot is dropped instead of being handled for the new client.

Server internals (HH-0177): the player store's record types are snake_case (account_record, character_record, character_summary, character_state, item_row, bank_item_row, indexed_value, equipped_item) and the account_db alias is gone. No behaviour change.

Login server (HH-0190): queued login messages carry their connection's id, so a request from a login connection that closed before it was handled is dropped rather than answered on (and then closing) a new connection in the same slot. Such a request is now not carried out at all: a character delete, password change, character creation or enter-game kick whose connection closed before the tick processed it no longer happens.

Server internals (HH-0195): removed the unused log socket the server opened to its own login port at startup, and the dead synchronous accept and socket-event paths (about 230 lines). No behaviour change.

Login server (HH-0192, HH-0194): a login connection that closes without sending anything is now noticed and freed (before, 2000 such connections would have filled every login slot), and polling login sockets no longer runs or restarts the shared network thread pool on the main thread. A peer that half-closes after sending a request no longer gets a reply; the game client never does this.

Login server (HH-0191): a closed login connection is freed at once; before, every one was kept in memory, socket included, for the life of the server.

Login server (HH-0193): a login connection that sends no complete message within 12 s of connecting is dropped and logged on the security channel (rate-limited), so silent connections can no longer fill the login slots. Character select is unaffected.

Server internals (HH-0196): removed the logout-hack check field, which nothing had read since the switch to async sockets. No behaviour change.

Skills dialog (HH-0198): rows use the original 3.82 colours again: dark blue for usable skills, white when hovered, near-black for unusable ones, with no drop shadow.

Front-end (HH-0199): the client version text is anchored to the bottom-left corner of the window at every resolution and aspect, on the copyright line row.

HUD (HH-0200): the EXP bar and its leather bar snap every edge to whole window pixels (including the UI area's window offset), so the bar rows have a constant height and the fill a clean edge at any window size; the copyright notice uses the same snap.

NPC animation (HH-0173, d-052): NPC walk frame times now use the value every Original-Helbreath client source agrees on (3.51, 2.20, 3.82 and others) instead of the faster values inherited from the project's base source; for example a Slime takes 960 ms per tile instead of 504. 77 cells changed; player timings unchanged.

Debug tools (HH-0204): the animation tuning view moved off the System Menu into a new Debug Menu (Ctrl+Shift+D in game), which exists only in Debug builds. The System Menu is back to its four tabs.

Server internals (HH-0134 C1-C2): motion rejects go through one motion_reply module, and a blocked move now carries a reason (held, blocked by an entity, blocked by terrain) that the server logs (rate-limited). The messages the client receives are unchanged.

Server internals (HH-0134 C3): motion confirms are sent by the action pipeline instead of each handler, and a motion request the server used to ignore silently (an unknown action, a bad direction, a target off the map) now gets a MotionReject, so the client is never left waiting. Normal play is unchanged.

Build (HH-0205): the SFML engine's Release configuration compiles as C++20 like everything else, so client Release builds work again.

Server (HH-0201): fixed 13 places that read the wrong map tile on non-square maps (arejail, elvjail, bisle): movement blocking, the map and movement data sent to players, player counts and Heldenian occupy flags now use the right tile.

Sprites (HH-0203): transparent pixels next to the art take the colour of the neighbouring art when a sheet loads, so sprites, items and dialog frames drawn smoothly at a scaled size no longer show a light (or dark) outline. Alpha is unchanged.

Client internals (HH-0134 C4-C5): the client tracks each unanswered motion request in a small ring and sends every motion request through one path; Debug builds journal sent requests, replies and corrections, and the agent bridge gains a Debug-only motion_test command for testing rejected moves. Normal play is unchanged.

Protocol 3 (HH-0134 C6): every motion request carries a sequence number and every reply echoes it; the server answers each request with exactly one confirm or a reject that names its reason (blocked by an entity or terrain, held, too fast with a wait time, bad origin, invalid). Late replies to requests the client has already moved past are ignored, so one refused step no longer snaps the player back several times. Magic carries the spell in its own field. Client and server must both be this build; older clients are refused at login.

NPC timing (HH-0212, HH-0213): NPC wander jitter and attack timing match 3.82 again (up to 0.3 s of random delay and a 600 ms attack floor; the server had multiplied these millisecond values by 15), and a fast NPC can no longer freeze when its attack-time reduction would wrap below zero.

Network safety (HH-0209): motion requests and replies are checked against their real received length on both sides; a short request is refused, logged (rate-limited) and counted toward the disconnect threshold, and a short reply is ignored. The wire sizes are pinned at compile time.

Ice from monsters matches 3.82 (HH-0214): Frost and Nizie cast their ice spell and roll one freeze, with no extra melee swing; Beholder and Ice Golem freeze at level 2 (actions slowed twice) and then swing.

Anti-aliasing is back (HH-0206), the way Helbreath-SDL offers it: System menu settings for World and UI smoothing at 0/10/25/50/75/100%, defaults World 0% (sharp, never blocky) and UI 50%. The smoothing treats every pixel edge alike, so the ground and walking characters are smoothed the same.

Packet size checks (HH-0210, HH-0211 server half): the server and the client refuse a message too short to hold its header, and every server handler now checks what actually arrived before reading it; a forged short message is logged and counted, and repeated ones disconnect. Normal play's shorter command layouts are still accepted.

Debug Menu tabs (HH-0208, test builds only): the Debug Menu has the System Menu's left-hand tab column and takes any number of tabs, with marks when some are scrolled out of view; Animation Tuning is its first tab. Both menus now build their tabs and rows from one shared kit.

Server hardening (HH-0217): eight old server handlers that copied a received message into a fixed buffer without a limit now bound the copy. None of them is reached in play today.

Server fixes (HH-0218 to HH-0222): party member names are sent where 3.82 and the client put them; the Heldenian teleport reply carries its message id so the client can read it; a player profile is sent with its text; eight server handlers that nothing called are removed.

NPCs act on 3.82's 300 ms rhythm (HH-0223): monsters step and attack at their action time rounded up to 300 ms, as in 3.82 (Slime every 2.4 s, Orc every 1.5 s), instead of up to 10% faster; the rest of the server still runs every 20 ms.

Client packet size checks (HH-0211): every client message handler reads only what actually arrived and ignores a message too short for it before changing anything; map data, item lists, party lists and text tails are bounded by the received size. Party member names now read correctly, and an empty party list clears the list.
Anti-aliasing strengths are applied when the game starts rather than by the splash screen (HH-0216).

Party member list works (HH-0218): the server answers the client's member-list request again, so the party dialog lists every member (as in 3.82, it fills in when the party forms and on Members).

Smooth corrections (HH-0134 C7): when the server refuses a step, the player glides back to the server's tile over 200 ms instead of snapping (a snap only beyond 1.5 tiles); late replies to steps already moved past are ignored. Walking into a player or monster bumps and walks around it, a wall stops you, and moving too fast waits briefly and carries on.

Ice resistance matches 3.82 (HH-0215): the freeze roll uses 3.82's formula (resist floor 10, NPCs resist half their magic resist, the attacker's ice ratio counts) and admins are immune; the ice weapon's freeze on players now respects ice resistance too.

Spell casting has its own message (HH-0134 C8): the spell, its target tile and the target's id travel in named fields instead of a shared command layout, and a short or malformed cast is refused.

The in-game help no longer lists chat commands this server does not have (/fi, /setpf, /pf, /hold, /free, /tgt, /rep+, /rep-), per the ruling to leave the 3.82 extras out (d-054).

More 3.82 ice (HH-0225, HH-0226): monsters with ice spells cast them and can freeze you; the ice GBH freezes players and monsters it hits, and the ice special-ability weapon freezes monsters as well as players. Every freeze is resisted the 3.82 way.

Server-clock action timing (HH-0202): the server times walking, running, attacks and casts by its own clock only and no longer trusts the client's clock; a refused action always says how long to wait.

Ice back to the original game (d-055): the ice GBH freeze, ice weapons freezing monsters and monsters casting the ice line spell were 3.82 private-server additions and are removed; the 3.82 ice resist roll and monsters' single-target ice spell stay.

Cleanup (HH-0229): the server's old client-clock timing fields and checks are removed.

Attack burst tightened (HH-0202): from standing still the server now accepts at most 2 quick swings at once (was 3); walking, running and casting are unchanged.
Network (HH-0207): the server now sends a player's queued messages in one write instead of one write each; Debug servers get a `traffic <char>` console command that shows that player's message rates.
Haste removed (d-056): the Haste spell was not in the original game; the spell, its status and its speed-up are gone.
Internal (HH-0207 E3-E4): the server's entity broadcast moved into one entity_stream module and the client parses entity messages into one event before applying them; no gameplay change. Send-failure log lines now cover every send under one 5 s throttle.
Test tooling (HH-0235): the Debug client bridge can send a burst of attacks (motion_test action=attack_burst) to check the server's attack limit.
Security (HH-0234): a request for one player's or monster's details is answered only when the requester could see them anyway (same map, in view range); invisible admins are no longer revealed to other players.
Test tooling (HH-0207): Debug servers take /traffic <char> from a GM in game chat, the same report as the console command; admins the GM could not see answer "not found".
Test tooling: the Debug bridge no longer lists the empty cell a departed player leaves behind (it was never drawn).
Network (HH-0207 E5): every player and monster update now travels in one batched message per player, sent once per server pass, instead of one packet per event; the old per-event packets are gone. Client and server must be updated together.
Server (HH-0236): a spell request with an invalid facing direction is refused like an invalid move; teleport and Heldenian gate rows with an invalid direction are logged at load and face south.
Client (HH-0237): a player or monster whose details arrive while it is just off screen is asked for again (up to 3 times, 2 s apart) instead of staying invisible until it moves.
Monsters (HH-0232, d-059): a Wyvern casting Blizzard now deals the spell's damage along its line and around the target, with a chance to freeze, instead of only showing the effect.
Fix (HH-0240): a GM turning /invis off now reappears properly to other players, instead of as an invisible nameless player; a player leaving view no longer leaves a stale id on its tile.
Login screen (HH-0242, d-064): the login panel starts fading in 100 ms after the screen appears instead of 500 ms.
Smoother frames (HH-0239, d-062): with vsync off the frame cap now waits once for a fixed deadline after each frame instead of polling, so the 20 ms hitches are gone (cap 100: 54 -> 97 fps); a game window in the background still handles the network and input while drawing at 5 fps.
Faster map drawing (HH-0239, d-063): ground tiles are drawn in one batch per tile sheet instead of one call per tile, so the map takes about 0.35 ms a frame instead of 6.3 ms; a 100 or 144 fps cap now holds (was about 90).
Fewer false disconnects (HH-0243): unanswered move requests now expire after 3 s, the server answers a dead player's move instead of ignoring it, and a refused move is cleared even at 0 HP, so the lag check can no longer drop an idle client; when it does fire it now logs why.
Server fix (HH-0238): a monster's area spell no longer reads unset values on empty tiles.
Admins (HH-0241): changing an online invisible admin's level updates who can see them at once. GM /regen (HH-0244) now refuses a dead target instead of half-reviving it.
Server fix (HH-0245): the freeze resist check can no longer read an unset value.
Smoother camera (HH-0239, d-062): the camera now follows the player by fractions of a pixel, so the view moves an even amount every frame at any frame rate instead of pausing every other frame; standing still stays pixel-sharp, and clicks pick what is drawn under the cursor while moving.
Removed the unfinished observer mode (HH-0246, d-065); nothing could turn it on. A proper observer mode is a later feature.
Debug tooling (HH-0207 E6): journal records for the batched entity updates and an entity_test bridge command for testing desync heal, malformed frames and late full-data replies; Debug builds only.
Network (HH-0207): nearby player and monster updates now travel as one batched message per server pass; a client near a crowd receives about 4-6 messages a second instead of 47-60, and a third of the bytes.
Debug tooling (HH-0247): journal records for why an entity is placed, skipped or dropped on the map, and bridge tile/cell_dump queries; Debug builds only.
Client fix (HH-0250): a monster or player whose position the client had cached stale is now placed when its details arrive, instead of staying invisible until a later retry.
Server (HH-0249, d-067): the server now tracks which players and monsters each client knows, sends an entity's full details only when a client first sees it, and short updates only to clients that already know it.
Admins (HH-0251): /invis and changing an online admin's level now update who sees whom at once, for the admin and for the player whose level changed.
Server fix (HH-0253): an item picked up, or a spell field or mineral that ends, at the very edge of your view now disappears for you too instead of lingering until you walk away.
Network (HH-0252, protocol 4): the client no longer asks the server to resend a player or monster it lost track of; the server now sends exactly who is in your view, and the client keeps one it could not place for a moment and puts it back on its next move. Old clients must update.
Farming fix (HH-0256): seed bags plant crops again on farm tiles; planting on a tile that already has a crop now says you cannot farm there.
Server fix (HH-0257): town guards spawn again when a player attacks another in Aresden, Elvine or Default; Energy Spheres no longer fail silently.
Client fix (HH-0255): a monster that stepped onto your tile, or was pushed off its own, now reappears as soon as its tile is free, even if it only attacks or stands still.
GM commands (HH-0261): /begincrusadetotalwar and /endcrusadetotalwar are back (GameMaster, with /gm on), as in 2.20.
War fix (HH-0257): crusade structures, construction kits (Aresden can now build cannon towers), summoned war units (on the summoner's side) and Heldenian towers and gates find their monsters again; players can no longer summon generators or mana stones.
War fix (HH-0260): scheduled crusades start again, every week on their scheduled days (at most one per day).
Server fix (HH-0262): a refused construction kit and every Heldenian start no longer use up a map's monster slots; the kit's placement check now scans the right rows.
Monsters (HH-0257): the random spawners now produce every monster they list; Giant Ants, Orc Mages, Scorpions, Amphis, golems, Trolls, Ogres and others appear where they never did before.
Security fix (HH-0264): war units can only be summoned during a crusade, and the free 3.82 war units can no longer be summoned at all.
Data fix (HH-0258): the crusade invasion units show their own names (XB-, XW-, XY-, YB-, YW-, YY- Aresden/Elvine) instead of all being called Catapult; the Abaddon map's apocalypse boss points at Abaddon.
Internal (HH-0265 C1): the server's action budget rule now lives in the shared action timing header, pinned by compile-time checks; no gameplay change.
Internal (HH-0265 C2): action wire ops, frame-time modifiers, slide choice, budget and burst rules and animation names now come from one shared action table; no gameplay change.
Internal (HH-0265 C3): the server runs each player action through one handler table (gate, resolve, side effects, broadcast payload); no gameplay change.
Internal (HH-0265 C4): the client's action lock, request shape, movement lists, tile placement and cast cancel read the shared action table; no gameplay change.
Internal (HH-0265 C5): the client draws, highlights and reacts to each action through one handler table; no gameplay change.
Internal (HH-0265 C6): the client runs each requested action (step, swing, dash, pick up, cast) through the handler table; no gameplay change.
Internal (HH-0265 C7): the client's action count is deduced from the shared table (15 -> 11); the agent bridge reads the table; docs say how to add an action.
Security fix (HH-0271): shops sell only what a keeper on your map stocks, quantities are capped at 50, and a bad item id can no longer hang the server.
Security fix (HH-0270): dash swings are always normal hits, melee reach is checked on every swing (large monsters from 2 tiles), unknown or mismatched attack types become a plain swing, and a spell release needs its precast.
Security fix (HH-0272): trades can no longer overflow, swap an offered item, carry a confirm into the next trade, or drop items on the ground; adding an item after a confirm cancels the trade.
Security fix (HH-0274): the free city-hall teleport to dglv2 is gone, a teleport needs a fresh approval for your tile, and war units spawn beside the summoner.
Security fix (HH-0276): crusade duties accept only real duties, only during a crusade and only after login finishes; the 3000 commander points can no longer be re-granted.
Security fix (HH-0273): client-supplied indexes in hero mantle, build, slate and repair are checked before use; repair-all repairs only the items it quoted; a failed hero-mantle request no longer costs kills.
Fix (HH-0277): earning a majestic point now says an item upgrade is possible, a full bag says so instead of failing silently, angel requests that fail tell you why and no longer cost points with a full bag, and the server logs any notify it cannot send.
Fix (HH-0279, HH-0273): spells can be bought only inside a wizard tower, as in 2.20; spell-cast admit and Heldenian flag placement no longer read outside memory on bad input.
Fix (HH-0279, HH-0275): the bank works only at a warehouse, as in 2.20; a recall scroll cannot be used within 10 seconds of taking damage, on the client and the server.
Internal (HH-0278): the tester menu is switched by one definition in build_flags.h (d-073); Contribution is no longer tester-only.
Fix (HH-0275): potions and scrolls can be used at most once every 100 ms (d-076); the client waits 110 ms after each use so honest play is never refused.
Cleanup (HH-0273, HH-0277): the dead repair-all-delete message is removed (d-075); a dead player's angel request is ignored.
Internal (HH-0285): the Debug agent bridge can send a crafted game packet (hb_send_packet), for live exploit tests.
Cleanup (HH-0283): dead protocol ids removed in both directions (d-075): 21 request ids, about 30 notify ids, 16 login reply codes, their structs, handlers and leftover UI paths; no wire value changed.
Fix (HH-0284): items created by a GM no longer have a count of 0, and saved items with count 0 are repaired on load, so they can be traded.
Security fix (HH-0281): the server ignores gameplay commands until it has sent the player's init data, so a modified client can no longer act on stale state during login.
Feature (HH-0280): the city-hall teleport list works again: paid teleports with the 2.20 level, side and gold checks, seeded with the 2.20 and 3.82 entries (d-077). sql_release 0.2.0 (d-078).
Cleanup (HH-0286): CommonType split into request and event enums; all teleport message ids live in one block; client_messages.h removed. No wire change.
Client: the restart countdown starts idle (-1), so a fresh login no longer sends a restart request before init data (HH-0281).
Client: a pending knockback is cleared on death and on new init data, so a stale one is no longer replayed and refused after respawn or teleport (HH-0291).
Client: the city-hall teleport list no longer shows a fixed 5000-gold header; each entry shows its own cost (HH-0289).
Server: an arriving player is shown every player in view on the map, even one whose tile was overwritten; a player placed by the fallback lands on a free tile, not stacked on another (HH-0290).
Server (tester menu): "Add 1m gold" adds as much as the weight limit allows, reports when nothing fits, logs the real amount, and no longer leaks the item on a stack merge (HH-0292).
Server: the fishing notifies are sent through typed FishingManager senders instead of the generic notify switch; wire bytes unchanged (HH-0287, first family).
Code: banner blocks, //////-bar file headers and tombstone comments removed from first-party code; kept descriptions are /// <summary> with <tags> (HH-0296, d-080). Comments only.
Shared: protocol 5 typed request and notify structs and new message ids added beside the protocol 4 ones (HH-0288 package S); nothing existing changed, protocol_version unchanged.
Code: comments moved to the top of functions as /// <summary> doc comments with topic <tags>; restating and commented-out comments removed; body comments kept only where needed (HH-0297, d-080). Comments only, 450 files.
Shared: protocol 5 structs for the quest prize (reward kind, item id, contribution change) and the magic and dynamic-object events, beside the protocol 4 ones (HH-0288 S2).
Protocol 5 (HH-0288 packages V, C1, C2): server and client use typed per-message structs; the server finds NPCs and give targets from their object ids and checks map, range and shop stock; login failures show a reason; the force-login prompt is back; death shows the attacker; quest rewards show the prize and contribution lines. protocol_version is still 4 until package F.
Protocol 5 complete (HH-0288 package F): protocol_version is 5, so older clients are refused; the protocol 4 messages are removed; the death, login-failure, teleport and recall messages moved to the language file.
Obtained items go to the first free inventory spot instead of piling at one place (HH-0293).
Tester menu teleport list: taller rows, whole-row click targets and a hover highlight (HH-0294).
Every new bag item, bank withdrawals included, takes the first free inventory spot; identical items no longer share one spot (HH-0293).
The server refuses and logs an inventory position outside the inventory or a slot that does not exist (HH-0299).
The inventory position range is one shared constant for client and server; positions saved out of range are clamped when a character loads (HH-0302).
Tester Set level tells a traveller why it stopped at level 19 (HH-0301).
New stackable items (tester create, manufacture, crafting) start at count 1 instead of 0 (HH-0298).
Quests, crafting and potion recipes are no longer wiped on the first server tick; majestic points zeroed below max level now update the client; saved stacks with count 0 load as 1 (HH-0303, HH-0304, HH-0298).
Brewing or crafting a recipe whose result item does not exist is refused with the ingredients kept, and the server logs such recipes at startup (HH-0305).
Quest remaining count shows right after accepting; tester Set level sends level-up only when the level changes; crafted items keep their durability across a relog (HH-0306, HH-0307, HH-0308).
Game messages from index 37 on are no longer shifted by stray spaces; the crusade end text shows in full (HH-0311).
Potion recipes make the Health, Mana and Revitalizing potions they name, and the Magic Necklace (MS) recipes give the next necklace in the chain (HH-0305).
The Elvine crusade start text addresses Elvine's soldiers, and non-citizens see the 2.20 neutral crusade text again (HH-0314).
A crusade text replaces an already open text window; the agent bridge reports reopened and map-change-closed windows (HH-0318, HH-0321).
Items merged into a stack are freed instead of leaking (HH-0322).
Bars, coals and wares no longer stack, as in the original, so crafted ones keep their own purity and durability (HH-0317); farm fish points sit on fishing water (HH-0313).
Fishing dialog shows the fish's name and icon again instead of Unknown Item (HH-0327).
- Item prices follow the original game: 190 items take their original price and fish sell at their original values; the 157 items only 3.82 has take their 3.82 price (HH-0315, HH-0326).
- Fish points that were not on water in Elvine and Aresden are removed (HH-0316).
- The Magin gem recipes are named Magic (HH-0309).
- Shields and armour upgraded with the Merien stone keep their extra durability after a relog (HH-0310).
- The Santa Costumes and the Crafting Vessel are sold only in December; the months are a live server.json setting, shops.seasonal_stock (HH-0325).
- Server notice messages are held as strings; the old CMsg class is gone (HH-0330).
- The client CMsg chat and message class is gone; chat and the Text dialog hold their lines as strings (HH-0331).
- Server game.cpp: 486 lines of commented-out code and two never-defined declarations removed (HH-0357).
- The server's shared G_cTxt text buffer is gone; the resurrection-hack warning logs its own message (HH-0338).
- The server's database layer takes and returns modern strings instead of raw char buffers (HH-0340).
- The client's shared m_msg buffer is gone; login and account results use a typed value (HH-0336).
- The server's unknown-message warning names the sender and no longer logs raw client bytes; each war tower kill logs its own side (HH-0362).
- Server: leftover dead code removed (always-false block check, two unread walk and run timers, trailing commented calls) (HH-0361).
- Client: six functions moved out of CGame to the journal, camera, teleport, network message and inventory files (HH-0348).
- Client: the unreachable Overlay_Msg and its game mode are deleted (HH-0363).
- Server: the 13 party handlers moved from CGame to PartyManager, item_instance_of to ItemManager; a dead duplicate NormalizeItemName removed (HH-0352).
- The login server never reads past a name or password field; a field with no terminator is refused instead of being cut to 10 characters (HH-0364).
- Character creation refuses an empty or invalid name before touching the database, and says so (HH-0359).
- Dialog content is clipped to its content area in the framework; long fixed texts wrap instead of spilling or losing letters, and the Text and NPC talk dialogs wrap and scroll by rows (HH-0323, phase 1).
- Two command hall texts are shorter ("... will be given out.", "Maximum summon points : 12000."), the crusade Help link sits 10 px further left, and NPC talk shows 15 rows (HH-0323).
- With dialog transparency on, the Text dialog no longer prints colour marker characters (HH-0323).
- A password changed to one with punctuation such as . or _ works at the next login; the server refuses an empty new password (HH-0371).
- Server: item/crusade notifications, packet guards, play modes and the spell release check moved out of game.cpp into their own files (HH-0352).
- The remaining dialogs draw their content inside their content area; item pictures stay inside the bag and long names and messages wrap (HH-0328).
- The crusade constructor and soldier dialogs drop "Construction location: " or "Teleport position: " when the whole line does not fit; the item creator search takes 13 characters (HH-0328).
- The constructor dialog no longer overruns its map name buffer on long names (HH-0373, stopgap).
- Client: 18 functions moved out of game.cpp into the chat, cursor, screenshot, skill, menu character, sprite residency and network message files; one forwarding function dropped (HH-0349).
- Server: shop contents, day/night and weather, and chat handling moved out of game.cpp into their own files (HH-0352).
- Client: map names are returned as text instead of written into a caller's buffer (HH-0373).
- Client: level experience, BGM start, dialog texts, item-on-hand and aura checks moved out of game.cpp (HH-0348); chat_line is in hb::client (HH-0368).
- Account and character names are 1-10 letters and digits and new passwords 8-10 printable ASCII characters, checked by one shared header on client and server; password boxes no longer filter text (HH-0365).
- Shared, server actions, controls and SFML engine: unnamed namespaces in 15 files became their subsystem's namespaces (HH-0347, first batch).
- Client: password boxes no longer copy or cut to the clipboard (HH-0383) and no longer skip a character that does not fit while taking later ones (HH-0382).
- Client and SFML engine: the draw and measure API takes std::string_view (HH-0334).
- Server: map data composition, special events, notices, player session, config reload, lottery and angel items and map queries moved out of game.cpp into their own files (HH-0353).
- Server and shared: unnamed namespaces in 17 files became their subsystem's namespaces (HH-0347, second batch).
- Items: the Dark Knight Full-Helms use the Full-Helm picture instead of the hauberk's, and item 706 is named Dark Knight Hauberk (M) (HH-0374).
- Client: dialog text that does not fit ends in "..." and shows whole in a tooltip under the mouse; repair costs, map marker coordinates and the minimap stay inside their areas (HH-0369, HH-0375, HH-0376).
- Client: click and command handling, config sync, map data handlers and the login session moved out of game.cpp into their own files (HH-0350).
- Server: login entry, force recall, connection monitor, client motion, config and formula reload, init data and map registration moved out of game.cpp (HH-0354).
- Client: event list, top message, NPC names and types, map name cache, text buttons and the version line moved out of game.cpp; the config and login forwards on CGame are gone (HH-0351).
- Server: a failed character delete or enter-game is answered instead of ignored, and four log lines escape the name (HH-0380).
- Server: unknown-message warnings are capped per client (HH-0367); the dead apocalypse ender (HH-0366) and four uncalled handlers (HH-0370) are gone.
- Client: magic, crusade, entity update, item and motion handling moved out of game.cpp to their subsystems (HH-0351).
- Server: dice, event broadcasting, NPC creation and player stats moved out of game.cpp to their subsystems (HH-0355).
- Client: /tooff <name> hides one player's chat and /toon <name> shows it again, as in 2.20 (HH-0378).
- Client: list indexes from the server and shortcuts are checked (HH-0389); a config reload outside the game cannot crash (HH-0385); small faults and dead code (HH-0386).
- Client: map tile, object and item lookups are checked against their arrays, and malformed map data is refused (HH-0391).
- Client: unnamed namespaces in 38 files became static functions or their subsystem's namespace (HH-0347, third batch).
- Server: admin, progression, config distribution, player persistence and teleport handlers moved out of game.cpp to their subsystems (HH-0355).
- Client: a map position of -1 is no longer taken for an unloaded map (HH-0392); short map files and bad step directions are ignored (HH-0393).
- Client: text fits are decided by the width drawn at the active UI scale, so lines and repair costs are not cut at odd window sizes (HH-0384).
- Client: a shop reply for another shop is ignored and an empty shop does not stay open (HH-0358); new bag items avoid pictures as shown (HH-0377).
- Server: direction tables are constexpr and the socket poll is declared once (HH-0355).
- Client: event list and stat value helpers take string_view (HH-0335).
- Client: settings, socket events, packet sending, number format and window state moved out of CGame to their subsystems (HH-0356).
- Client: aligned text starts where it does at 1x, so no left edge is cut at scaled UIs (HH-0396).
- Server: position and move-location tables are computed at compile time and constant (HH-0355); map data skips cells outside the map (HH-0394).
- Client, server: one shared constant for the config and palette page size (HH-0395).
- Server: message queue and server config functions moved out of game.cpp (HH-0356); no-attack areas, war NPC and flag tiles and the map index are range-tested (HH-0397).
- Client: mode changes and raw packet sending moved out of CGame; the game message switch only dispatches (HH-0356, HH-0346).
- Client: a refused delete or enter-game request says the server refused it, instead of always blaming the password (HH-0387).
- Client: a login refusal during a server change is shown and returns to the main menu (HH-0400).
- Client: on_timer is a short sequence of named functions in their subsystems (HH-0346).
- Client: Escape on the connecting and waiting overlays in game returns to the main menu (HH-0401).
- Server: msg_process moved to msg_dispatch and split into client and login message functions (HH-0356).
- Client: entering the game shows Connecting until the game link is up (HH-0404).
- Client: C string calls replaced by std::string and bounded packet text; two chat buffers that long text could overflow are gone (HH-0337).
- Server: client and NPC type index tests no longer let one value past the end, and a party client test works (HH-0398).
- Server: client_common_handler moved out of game.cpp and split into named functions (HH-0356).
- Client: the last C string calls replaced; entity and target names are std::string (HH-0337).
- Client: effect creation, effect lights and weather split into small named functions (HH-0405).
- Server: send_notify_msg dispatches to four notify families in notify_sender; the tester notice 'Teleport failed' uses an ASCII hyphen (HH-0356).
- Server: skill, party, member and NPC indexes are tested before use (HH-0414).
- Server: crusade meteor strikes hit the strike points again; destroyed points are restored for the next crusade (HH-0415).
- Client: dialog text parameters, name tables and small returns are string_view; three packet texts are read bounded (HH-0413).
- Client: arrow, hit and footprint effects no longer read past the height table or divide by zero; NPC arrows had read far past it (HH-0417).
- Client: effect updates and area spells split into small named functions (HH-0405).
- Client: commander and constructor dialogs split into small named functions (HH-0410).
- Server: game.cpp's boot, timers and session code moved out and split into named functions (HH-0424).
- Client: NPC arrows start at the shooter's height, as in 2.20 (HH-0436).
- Client: the triple energy bolt's sound measures its own distance (HH-0437); the aura renderer shares the bounded height lookup (HH-0438).
- Server: Heldenian gates use their own NPC slot, and empty gate rows spawn nothing (HH-0426).
- Server: party ids stay inside the party table, and joining another party no longer deletes it (HH-0427).
- Server: a dynamic object lookup off the map answers nothing, and an off-map add is refused (HH-0428).
- Client: soldier, crusade job, command hall and city hall dialogs split into small named functions; crusade map maths shared (HH-0410).
- Client: party and quest dialogs split into small named functions (HH-0410).
- Client: effect drawing split into small named functions (HH-0405).
- Server: startup, console and admin commands split into small named functions (HH-0424).
- Both: bank slots are 16-bit on the wire (protocol 6); the cap is configurable up to 2000, 120 by default, and the server enforces it before the item leaves the bag (HH-0390).
- Client: the crusade map dialogs share one base, the city hall dialog its repeated drawing (HH-0410).
- Server: notification texts stop at their terminator, so memory after a name is no longer sent (HH-0439, first part).
- Server: the config caches are sent only to a client that has logged in (HH-0440).
- Client: item and hair colours the palette does not hold are drawn untinted instead of reading past it (HH-0458, first part).
- Server: Ctrl-C, closing the window and SIGTERM/SIGHUP save and shut down cleanly (HH-0443); console, reload and set-admin leftovers of the long-function split (HH-0424).
- Both: bows and spells share one range (12 columns, 9 rows up, 8 down), and a bow click beyond it walks nearer (HH-0463).
- Both: melee reach comes from one shared table; the storm blade reaches 3 tiles on both sides (HH-0491).
- Server: poison needs a landed, allowed hit (HH-0446).
- Server: fixed-width names in packets carry zeros after their text (HH-0439, second part).
- Server: party slots stay consistent on join, leave, dismiss and disconnect, a member cannot join a second party, and a waiting requester is freed when the target can no longer answer (HH-0429).
- Client: the panel kit uses the new HD art (buttons, gauges, sliders, skill arrows), drawn nearest at every scale (HH-0497).
- Server: login, takeover and session text is bounded, and the last raw string copies in the held files are gone (HH-0439).
- Server: item, bank and fishing fixes: poison prefix and manufacture rules, every bank refusal answered, dropped rows logged, mining limited to 2 tiles and fishing to the visible screen (HH-0445, HH-0450, HH-0494, HH-0495).
- Server: account lookups tell a missing row from a database failure, and the login attempt limiter exists (nothing calls it yet) (HH-0372).
- Server: the Linux shutdown guard keeps an ignored SIGHUP ignored (HH-0443).
- Client: item colours are unsigned everywhere and a missing colour id no longer creates one; the last palette sites converted (HH-0458).
- Client and server: a party holds 8 members, leader included, as 2.20 (HH-0489).
- Client: the party name list is emptied on create, disband, clear and leaving (HH-0504).
- Client: NPC query dialog functions split (HH-0410), bow walk-in follow-up (HH-0463), a bank list mismatch is logged (HH-0495), and the login refusal reasons 9 to 11 exist (HH-0372).
- Server: a teleport to a map that is not loaded is refused and answered with nothing changed, and revival ends Pretend Corpse (HH-0502, HH-0507).
- Server: a takeover saves the old session first and refuses the new login when that save fails (HH-0503).
- Server: character settings that overflow or crash are refused at boot, level-ups stop at max_stat_value and every refusal corrects the client (HH-0454).
- Build: TEST and PROD refuse while TESTER_ONLY is active (HH-0476).
- Server: the config, init data and skill senders no longer use a client after deleting it (HH-0444).
- Server: second login attempt layer, not called yet (HH-0372).
- Server: a quest offer can be accepted once, on the map it was made on (HH-0448).
- Server: construction kits, flags and seeds only within the screen and with a pace (HH-0449).
- Server: a dye that is not used on an item is kept (HH-0510), and items are kept in more uses that do nothing (HH-0511, d-106).
- Server: item and bank leftovers (HH-0495).
- Client: panel kit and action bar art is drawn nearest at every scale, UI anti-aliasing blends the seams of enlarged art; project files list kit_art and the headers color_palette, attack_reach and cast_range (HH-0500).
- Client: the NPC action dialog no longer reads an emptied slot (HH-0496).
- Client: an item's maximum durability is worked out as the server does (HH-0460).
- Client: an item the client does not know is listed as "Item <id>" with a blank picture instead of another item's picture (HH-0461).
- Login: limits on failed logins and account creation per address, a taken account name has its own allowance (10, then one per 30 s), repeated failures no longer ban an address for good, and log lines of failed logins are capped. Refused deletes and enter-game requests tell the player why (HH-0372, HH-0399, HH-0474).
- Server: party name copies are bounded and read no bytes past the name (HH-0439).
- Combat: an attack in war mode at something that can be hit, or that lands damage, ends the attacker's invisibility (HH-0526).
- Server: an admin-invisible player's position is no longer in map data, and swings, spells, gives and exchanges cannot find them by id (HH-0523).
- Server: spell code no longer uses a client after deleting it (HH-0444).
- City Hall: hero combatant capes (427, 428) at 500 enemy kills, and hero cape upgrades no longer point at items that do not exist (HH-0512).
- Items: Blonde Ore is mined, Blonde Bar only manufactured (HH-0531). A Merien stone raises a bar's or coal's purity to 100%, kept on the item itself (HH-0532). Six item id constants named the wrong item (HH-0539).
- Server: item lookup by name no longer cuts names at 20 characters (HH-0527).
- Server: two mining comments name Blonde Ore (HH-0531).
- Server: a character that is in the game cannot be deleted (HH-0453), and a save writes only the row of the account that loaded it, never creating or taking over another one (HH-0501).
- Client: button text is vertically centred and UI text has its former weight again; small button labels are Tahoma regular 11, smoothed, at the font's own spacing (d-116); button panel and action bar art updated (HH-0521).
- Resurrection: an offer ends after 60 seconds, on death and on restart, a late Yes is told so and no longer disconnects, and the dialog closes with it (HH-0451).
- Server: a save that fails is kept in memory, retried and written to a block file; the account stays blocked until its characters are saved or an operator accepts (HH-0505, first part). New console command `unsaved`.
- Server: `/event <name> <parameters>` starts and ends world events and replaces the crusade commands; Heldenian can be started and ended, its flags, towers and summons are cleared, owed crusade and Heldenian rewards are paid, and a full crop map can be planted again (HH-0441, HH-0490, HH-0542 to HH-0546, HH-0549, HH-0551, HH-0552).
- Items: Berserk wands give +25% damage on all spells, the Dark Mage Magic Staff and Wand lose their +1 melee, the wand saves 30% mana (HH-0540); angelic pendants can be upgraded (HH-0530); fishing and item amount faults fixed (HH-0529, HH-0534, HH-0517).
- Server: teleports are approved once and refused without losing a ticket, quest or trade (HH-0403, HH-0492, HH-0506); hardening of the console, password hashes and null clients (HH-0416, HH-0498, HH-0499).
- Client: front-end screens scale to the window's height and are centred, so nothing is cropped on ultra-wide windows (HH-0553, d-125); regular buttons and tabs are 74x20, large ones 207x28 (HH-0522).
- Client: item amounts, sales, trades and bank moves act on the item shown, and a slot never stays locked (HH-0513, HH-0517, HH-0518); angelic pendants can be upgraded from the upgrade window (HH-0530); a refused teleport no longer hangs the screen (HH-0506); Commander and City Hall text faults (HH-0462).
- Combat logout: a fighting or affected character that disconnects stays as a body (10 s, immobile; immune only when the line was lost or the server stops), any hit cancels a voluntary logout, and a login waits until the body left (HH-0465, d-119).
- Server: at a stop every character is blocked and written before the first save, so a killed stop leaves a saved character or a block, never a lost one (HH-0505, second part).
- Client: logging out clears the previous character's world, and no world is drawn until the new one is complete (HH-0561); music and holiday snow follow the new location (HH-0562, HH-0563); refused sell, repair, exchange and quote requests free their slot and say why (HH-0535); front-end pictures fade into the black sides on ultra-wide windows (HH-0560, d-125).
- Items: seven duplicate items (7, 102, 711, 713, 714, 729, 731) become their twin when a character loads (HH-0533, d-122); rows whose item no longer exists are kept instead of deleted (HH-0538); five items lose a gender value nothing can meet (HH-0555).
- Client and server: the item cache hash includes the armour class, so a login no longer downloads every item again (HH-0558).
- Client: the Slates dialog draws the recreated stone tablet art at its own size (HH-0570).
- Client: a mouse button held through a login or a teleport does not walk the character until it is released, dialogs and items can be dragged on a refused teleport tile, and the leftover billing text is gone from Select Character (HH-0569).
- Server: the crusade-ended notice at login goes only to a player of an earlier crusade, as in 2.20 (HH-0569).
- Server: an overloaded player may sell when the sale makes them lighter and may give items in a trade, but receives nothing in it (HH-0564, d-127); an emptied offer cancels the trade.
- Server: a sale's quote and confirm share one price and one set of refusals, and a sale whose gold has no place is refused instead of dropping it (HH-0568).
- Items: the four magic gems of 3.82 (Magic Diamond, Ruby, Emerald, Sapphire), crafted by recipes 22-25; each gem's tooltip and the crafting window state its effect with the real numbers, and a gem starts at full durability (HH-0567, d-129).
- Crafting refuses an upgraded ingredient before anything is used up, as 3.82.
- Heldenian: contribution from 3.82's sources (a summon's kill, the war scroll, the winning flag), only in a running war; the Summon spell is refused on Heldenian maps and a flag costs 10 EK, as 3.82; a flag that cannot be placed is refused and kept (HH-0509).
- Server: a flag or mineral refused for lack of an object slot no longer leaves its tile blocked (HH-0582).
- Server: a body waiting out its forced logout takes no interaction from others at all: spells, party, crusade and GM commands included; poison and hits already decided are unchanged (HH-0465, d-119).
- Server: a summon that makes no creature releases its naming value, so a map no longer runs out of them (HH-0577).
- Combat: physical absorption stays capped at 80 per body part, armour and shield together absorb at most 90, and a hit that lands does at least 1; the tooltips state the numbers (HH-0581, d-133).
- Combat: Heldenian gates and townspeople (action limits 6 and 8) no longer attack, and gates do not move, as 3.82 (HH-0581).
- Monsters: the Fire Wyvern's melee damage row was negative; now 20 to 360, as 3.82 (HH-0583).
- Monsters: a townsperson called for help by a fleeing creature walks on instead of standing still (HH-0589).
- Server: at a stop, characters are saved in groups in one transaction, with the single save as the fallback, and the removals of saved players are written as it goes (HH-0505, layer C1).
- Characters: a majestic stat change lowers HP, MP and SP to the new maximum and no longer fills them, as 3.82, and is refused while dead (HH-0447).
- Characters: creation refuses looks the client cannot offer, and an invalid stored look is corrected when a character is loaded or listed (HH-0452).
- Items: the Hair Color Potion steps through the 16 hair colours again, as 2.20 and 3.82 (HH-0459).
- Client: an item dropped, sold, given, broken or taken off by the server leaves no worn position naming it, so equipping another no longer crashes, and a lost angelic pendant's bonus goes with it (HH-0599).
- Combat: a weapon swap asked for during a swing waits for the swing's end and then happens at once, and the next attack uses the new weapon's type and speed (HH-0597, d-134).
- Items: an item or scroll whose use would do nothing stays in the bag, and the player is told; a fizzled scroll is still used up (HH-0511, d-131).
- Items: the +N an item is made with belongs to the item itself, in place of a separate item for each +N; it counts toward the stone chance, the risk and the limit of 7, and adds no magic damage. Flameberge +3 needs level 80, and the second Golden Axe (292) is now the Golden Axe (74) (HH-0550, d-117, d-132).
- Commands: createitem and giveitem take an optional +N (HH-0550).
- Server: a stored item with a +N above its limit is kept and the log names the reason (HH-0550).
- Network: protocol version 7; client and server must both be rebuilt (HH-0511, HH-0550).
- Login: the world opens only when every page of every config set has arrived; a set without rows is one empty page (HH-0566).
- Client: config sets are cleared at each login, and a cached set loads only if it is complete and has the hash the server was told (HH-0566).
- Client: the login wait ends only after 10 s without any byte from the server; large or slow messages, and stalls of the client, no longer cut the player (HH-0566).
- Server: balance, palette and attribute-type hashes match the client's cache, so they are no longer sent at every login; a first config request in the server's first 30 s is answered; a failed balance send disconnects (HH-0566).
- Server: spending or moving stat points and reloading the server configuration now all recompute the same things: item effects, the requirements of worn items, HP, MP and SP limits, and swing speed. Taking off a two-handed weapon resets the swing speed (HH-0592).
- Server: an item or quest without a skill (the Hoe) no longer reads outside the skill list. A dash with no recorded skill is not refused. Stored skill levels and the chosen down skill are limited to valid values when a character loads (HH-0595).
- Server: a player whose connection goes silent can be hit and killed like any other until the connection timeout; the 7 s immunity and its setting `timing.lag_protection_ms` are removed (HH-0468).
- Server: every random roll is even on Windows and Linux and cannot be foretold from earlier rolls, so upgrade, drop, attribute and hit location chances are the stated ones; a random-waypoint NPC with one waypoint stays on it (HH-0588).
- Server: a character save writes only the bag, bank, position, equip, magic and skill rows that changed, instead of deleting and inserting all of them (HH-0554).
- Server: the rows a session remembers are trusted only while nothing else has written to `player.db`. The last save of a session always compares with the database and logs a warning if it had to repair something; statements on the player connection are kept prepared (HH-0554).
- **HH-0609:** the font licences are in `licensing/` in the client folder instead of `fonts/`.
- **HH-0609:** tools/hba/hba_pack.py packs the asset trial into seven .hba archives and verifies them.
- **HH-0615:** client fonts, music, animations.json and item_sprite_metadata.json load from `data/general/`; unused Liberation Serif italics and carol0-2 are gone.
- **HH-0609:** tools/hba/hba_pack.py stores each picture with a <name>.frames.json beside it as a spritesheet entry with its frame table; .frames.json and manifest.json files stay out of the archives, and `manifest` writes each pack's hash table of its files.
- **HH-0609:** asset tools moved to .claude/tools/hba; every picture has frames, sheets are compact with a 2 px gap (sheet_repack.py), and the frame size a picture is drawn at goes into the archive as its logical size.
- **HH-0616:** hba-lib is vendored as an external prebuilt in sources/dependencies/external/hba (headers, Windows v145 and Linux libraries, hba.props, refresh.md) and linked into the client on both platforms; Client, SFMLEngine, CControls and AutoUpdater moved to the VS 2026 toolset (v145).
- **HH-0609:** the asset tree is tracked as staged/client/data, the source of truth for client assets (six packs, pictures with their .frames.json, configs in general/config, pack manifests); stored byte for byte (.gitattributes -text). The legacy staged folders go once the client loads everything from it.
- **HH-0609:** the client reads its assets from .hba archives (asset_library): fonts, music, animations.json and item_sprite_metadata.json come from data/general.hba, and a missing archive or asset stops the client naming it. The build packs staged/client/data into build/hba/client (build_archives.py, only changed packs) and deploy ships the six archives as data/*.hba instead of the tree; the packer moved to sources/build_tools/hba.
- **HH-0609:** sound effects load from data/general.hba through the display-id table general/config/sounds.json (205 sounds by kind and the same numbers as before, named files under general/sounds); the old numbered staged/client/sounds folder is gone.
- **HH-0609:** `hba_pack.py manifest` writes each pack manifest beside and moves it into place, removing the temporary on failure; the truncating open had failed on Windows with Errno 22 for general/manifest.json.
- **HH-0601:** client text comes from general/localization/client.jsonl by dotted keys (hb::client::localization: text, named {placeholders}, .one/.other counts, a missing key shows the key); the login screen and the connecting, waiting, connection-lost, version-mismatch and login-result overlays use it, with the broken English fixed. The server sends its own text and the recipes as two new login cache sets (Localization 9, Recipes 8; 10 sets, protocol 7 -> 8) from the new world table localization (52 NPC talk, quest offer and reward lines, seed regenerated); NPC talk, quest lines and the manufacture list read them (server_text), and bitemcfg.txt, gen_client_recipes.py and the server-owned contents files are gone.
- **HH-0609:** every picture the client draws comes from the .hba archives: entities, players, pets, worn models and the item atlas, effects by name (effect_sprites, no numbered slots), map tiles, objects, rooms, dynamic objects and minimaps (world_art; map files translated as read), dialog frames, the panel, HUD and map kits, cursors with their hotspots, and the front-end screens composed at runtime from screens.json. Sheets share one texture per archive entry (sprite_builder, sfml_sheet_cache); listed objects get drawn shadows (object_shadows, 124); the energy sphere is back as an entity; the inventory hovers and the fish, mineral and flag pictures were added to the tree. Live check: the client runs with no loose sprites folder.
- **HH-0609:** the loose-file sprite loading is gone: sprite_folder, sprite_loader, gen_sprite_index.py, the file-path factory entry points and the sprite-root path; staged/client/sprites is removed (only a picture with an uncommitted local edit remains). Every picture loads through the archive sheet path.
- **HH-0619:** front-end screens (splash, loading, menus, login, character screens, quit) run at 60 fps at most whatever the Refresh Rate setting; a lower setting, VSync or the background limit still apply, and the world keeps the user's setting (Window::set_fps_ceiling, set on every screen change). Measured: 60 fps on the main menu and character select, 174 in game.
- **HH-0618:** the UI kit is batch drawn: one draw path in the renderer counts draws and texture switches, an order-keeping UI quad batch takes texture-region draws and flushes on any state, clip, view or target change and when a texture is destroyed or refiltered, and kit bakes share 2048 px pages (96 MB cap, 2 s idle eviction). The performance overlay shows draws and switches per category, Other and Total, and no longer counts itself. Measured (Debug, 2560x1080, three dialogs): 990 draws to 302, dialogs about 25-30 ms to 17.6 ms, pixel-identical; HUD-only Other draws 263 to 2.
- **Main menu labels:** drawn live at the plate's scale (no prebaked labels), plates scaled 1.3 around the group's centre, a fake-bold small-caps face with its spacing kept, and an inner bevel (light on the lower-right inner edge, dark on the upper-left) so the letters read as etched into the plate.
- **HH-0620:** the loading screen runs world tables, object shadow masks, `entities.json` and sound decoding on a worker thread (`loading_worker`, a fixed step table with a worker half and a main-thread half of about 6 ms a frame); shadow textures and the pixel fonts install across frames, the progress bar counts partial steps, errors end in one failed state, and a quit mid-load stops the worker before teardown. Fixed: the last loading stage ran twice, decoding every sound twice and leaking the first set. Measured (Debug, 3 runs): total load 4.1-4.2 s to 2.9-3.1 s, worst frame 1.8-1.9 s to 255-295 ms. Left: the pixel fonts still rasterise on the main thread (50-290 ms a frame).
- **HH-0622:** testing builds get a Debug button at the bottom right of the System Menu, styled like Log Out, that opens or raises the debug menu (until now only Ctrl+Shift+D); it hides while Apply/Revert occupy that corner. Other builds add nothing.
- **HH-0618 (G5 steps 1-3):** text glyphs, rect fills, outlines, gradients, rounded rects, pixels and lines go through the order-keeping UI batch (a piece joins an earlier run with the same texture only when it overlaps nothing in between); the Debug patching grid fills one rect per tile instead of 32 lines and counts under Background; the performance overlay gains "txt ms" and "txt dr" columns per stage, Other and Total. Measured (Debug, 2560x1080): three dialogs 302 to 77 draws, 16.4 to about 12 ms, pixel-identical; patching grid 20,508 draws and about 352 ms a frame to 4 draws and 2.7-4.5 ms; with three dialogs, text is about 6 of the Dialogs row's 12 ms.
- **HH-0621:** the six small TTF faces (Black Chancery, AvQest, Deathblow, Woundcut, Scratchmark, Wine Tahoma Bold) rasterise through FreeType 2.13.2 at native size, antialiased (d-143), replacing the 21x render point-sampled to 1:1; a Font Hinting checkbox (System Menu > Graphics > Quality, on by default, live, saved as display.fontHinting) turns hinting off. Advances come from the unhinted outline, so the toggle never moves text; five glyphs change width by 1 px. Measured load per face (Debug): 43-283 ms to 2-3 ms (106 ms for the first, which carries a one-time cost). FreeType headers vendored under sources/dependencies/freetype/.
- **HH-0624:** the panel kit's three flourishes come from the user's higher-resolution art, scaled to their old on-screen sizes (wave 32 px in the System Menu, debug menu and account screen).
- **HH-0618 (G5 step 4):** lightning drawn the Helbreath-SDL way: a jagged channel by midpoint displacement (32 segments) as additive quads, a wide blue glow and a narrow white core with half-strength side strands, through a new IRenderer::draw_texture_quad in the UI batch; each strike keeps its shape (seeded from its world tile, the Abaddon corpse from its object id). Testing builds gain an effect_test bridge command to spawn any effect between two tiles.
- **HH-0618 (G5 step 5):** world sprites (objects, effects, lights, weather, items) queue into the order-keeping batch instead of each drawing alone; runs remember the smoothing they were queued with, and a freed sprite sheet flushes its queued quads first. Shadows, shader-tinted draws and surface draws still draw on their own. Measured (Debug, 2560x1080, Elvine): effects 186 to 21 draws (5.2 to 2.8 ms), rain 112 to 1 (1.3 to 0.35 ms), town objects 51 to 27; town pixel-identical except animated content. Testing builds gain a weather_test bridge command.
- **HH-0618 (G5 step 6):** the 124 object shadows are packed onto shared atlas pages by the loading worker (page textures made on the main thread), and skewed sprite shadows queue into the batch in their own slot, so shadows batch without changing order against trees and objects. Measured (Debug, 2560x1080, Elvine): town Objects 25 to 12 draws, about 0.8 to 0.63 ms, pixel-identical except moving content; shadow texture creation at load 14 to 5 ms.
- **HH-0618:** the performance overlay's per-stage profiling works in Release builds: the bar shows "FRAME --" beside FPS, and hovering it starts profiling (applied at the next frame) and opens the same panel as Debug; closing it, or hiding the bar, stops profiling, so a closed panel costs nothing. Debug still profiles every frame.
- **Client:** Release builds connect to the local server (127.0.0.1) like Debug builds; DEF_TEST_SERVER in global_def.h, now commented out, points them at the public test server again.
- **HH-0627:** lightning takes Helbreath-SDL's shape: a midpoint-displaced channel with per-spell detail (lightning: 6 splits, wander 40, roughness 0.68, 3 forks; lightning bolt: 5 splits, wander 22, roughness 0.62, 2 forks) and SDL-style forks, seeded per strike. A fake bloom (two soft additive violet passes, 64 and 30 px) follows the main channel and, at lower strength, the forks. The old braided side strands are gone; the corpse storm's filler strands get no bloom. Every caller names its bolt kind.
- **HH-0628:** with VSync on, the client no longer keeps a CPU core busy. After each present it sleeps until 3 ms before the refresh and lets glFinish wait out the rest, instead of letting the NVIDIA GL driver spin in the kernel for the whole wait. Measured (Release, 60 Hz, VSync on): world 98% to 22% of one core, main menu 18% to about 11%; the overlay's Flip stage now holds the wait. The monitor rate is re-read about once a second, so a window moved to another monitor paces at its rate. Linux links OpenGL for glFinish.

Moved the offline game-art tools off the old loose sprites folder. Map rendering and previews now use staged asset atlases while preserving existing structure shadows.

Moved Crusade, Help and loading-screen text into the client localization catalog. Server news opens without a loose text file, and the client deploy no longer copies the legacy contents and sprite folders.

NPC dialogue now uses keys selected by the server and resolved from the client's login cache.

Windows and Linux builds now check the localization catalogs and statically recognizable key references.

The Help index now uses the client localization catalog for every topic label.

Bank instructions and shared dialog titles now use the client localization catalog. Builds also catch new direct text literals at the registered player-facing output sites.

Server notices now send cached localization keys with named text and numeric values. Notices wait for the client catalog to finish loading, and counted messages use the appropriate plural form.

Moved fixed text across game dialogs, tooltips and client notices into the localization catalog while preserving the existing wording and layout.

Localized character selection and creation help, shared button captions, and chat history and notification formatting.

Localized formatted client text with named values and singular and plural cooldown messages. Magic study and skill training now use server-selected localization keys.

Localized item transaction notices using cached templates and structured item references so names retain affixes and upgrades. City Hall menus and confirmations now use the client localization catalog.

The test client launcher now supports an explicit scratch working directory and backs up settings from that directory.

Map titles now come from the server localization cache, including arrival notices and tester destinations. Localized the account creation screen, password and delete confirmations, and connection wait text.

Localized Scan results while preserving the existing chat and history behavior. System Menu labels, display options, and the revert countdown now use the client catalog.

Localized Magic and Skill names and notices, and made live config reloads publish a validated localization catalog before the dependent names. Localized Debug and Tester menus, status overlays, and performance labels.

Localized Commander controls, HUD tooltips, stat dialogs, movement health feedback and logout notices.

Localized character stats, chat history, repair dialog, and Guide Map landmarks and coordinates. Moved additional exchange, fishing, NPC talk, and resurrection captions to the client catalog.

Localized NPC names from the shared catalog in nameplates, services, and NPC notices. NPC reload and offline editors now preserve stable name keys.

Localized spellbook, vendor, manufacture, Command Hall, Slate, and Crusade Job captions. Command Hall's soldier names now resolve through the NPC catalog.
- **HH-0630:** hero set effects show again: a full warrior hero set (helm, armor, hauberk, leggings) flames on a critical hit, and a mage hero set (cap, robe, hauberk, leggings) shows the casting effect. The client matches the sets by item id, as the 3.82 server does; the old check needed a shared set id that every hero item lacks, and the two sets share the hauberk and leggings.

Localized all item names through the server catalog while preserving item IDs, upgrades, and tester search. Localized NPC action prompts, nameplates, Commander tooltips, and party and whisper notices.
- **HH-0631:** the Meteor Strike spell draws its art from spells/meteor_strike, the falling meteor and its trail smoke, ground fire and explosion, through spell sprite ids and three client-only effect types (245-247). The Crusade meteor strike keeps crusade/meteor_strike. The two sheets hold the same pictures today, so nothing looks different, but each can now be edited on its own (2.20 drew both from the CruEffect1 file).
- **HH-0632:** the renderer has a subtractive blend (DrawParams::subtract: ground minus sprite, as the original PutRevTransSprite). Every effect the original drew that way uses it, so they draw dark again instead of white or grey: the meteor trail smoke (spell and Crusade), the Crusade casting smoke and structure-explosion smoke, the blizzard piece shadows, the worm-bite dust and the armor-break shadow.
- **HH-0632:** building chimney smoke at night has its own effect (CHIMNEY_SMOKE) drawn subtractively from shared/smoke; the Crusade's burning structures keep the crusade/meteor_strike smoke.
- **HH-0631:** the spell and Crusade meteor strikes share one path again: both draw spells/meteor_strike (flame, rock, ground fire, explosion), and every smoke (both trails, the Crusade casting smoke, building chimneys) draws shared/smoke subtractively, so an edit to either sheet shows in both. Only the Crusade structure explosion stays on crusade/meteor_strike. The separate spell sprite ids and effect types (245-248) are removed.
- **HH-0633:** effects and creatures draw with the original's blend modes: fire wall and fire field, poison cloud, ice storm, spike field, Abaddon (body, spirits, petals, flames, death), Wyvern deaths, the Energy Sphere, ice golem mist, crop glow, auras and the Infernia flames are additive again instead of half transparent, so they glow like the original. The original's RGB-offset tints now use its 5-bit scale, which restores the corpse fade-out, the fading effects and light flicker; the Dark Knight glare range matches the original.

Localized item affix names, tooltip effects, and Tester previews. Initial forced-recall warnings now use server localization.

Localized Item Creator controls and gem, mana-save, purity, and completion tooltip text.

Stored only unique names for item, NPC, magic, and skill localization references. The server and offline tools reconstruct the canonical catalog keys when they read them.

Localized client captions for config reload, Apocalypse, Heldenian, empty shops, and developer teleport diagnostics.

Localized locked-map warnings and operator broadcast chat using the server catalog. Localized the exchange submit button and the logout cancellation message.

Localized special ability activation and expiry notices, slate item feedback, the login News shortcut, and both developer test screens.

Localized Party invitations, configuration update banners, and the Commander cavalry tooltip. Refreshed Animation inspector names after catalog updates.

Moved ability equip and readiness messages and shutdown countdowns to the server localization catalog. Preserved ability state, timed milestones, and operator-authored shutdown text.

Localized startup errors and client stat changes, and preserved window cleanup when initialization fails.
Localized the authoritative level-up notice and preserved the order of stat updates and experience feedback.
Localized Party, City Hall, and quest captions and restored the named recipient in item stack prompts.
Localized the Item Upgrade controls, instructions, and material count captions.
Updated protocol 18 with keyed combat rewards and Crusade sphere messages, and published affix cache updates atomically.
Localized upgrade outcomes, quest details, and nameplates, kept recipe results tied to item IDs, and removed unused legacy English declarations.
Localized the remaining tooltips, Heldenian HUD, stat and war notices, and restored cached NPC names in warehouse receipts.
Closed HH-0601 after completing the conversion review and verifying the final developer deployment.
Closed the final localization audit gaps in combat, Crusade reports, menus, UI art and startup errors, and fixed UTF-8 handling for player text. Added English language selection and protocol 19 negotiation for the server localization cache, with live checks for cache recovery and replay.
Closed the reopened localization ticket after the protocol 19 developer deployment passed world entry and the revised localization paths passed live checks.
Closed eight verified tickets after checking deployed data, gameplay captures, and committed audit deliverables.
Verified seasonal shop purchase and empty-stock behavior, both Dark Knight Full-Helm renders, panel art, and the approved button sizes.
Verified damaging Fire Wyvern melee attacks in a private developer instance.
Verified natural town fish spawns, large-range server dice distributions, and bank withdrawals at slot-width boundaries and the configured cap.
Verified Pick Axe mining and the Blonde Bar recipe with live drop, crafting and saved inventory evidence.

Verified password input protection and game connection recovery in the running client. Reopened the Slates dialog ticket after finding a clickable area mismatch across UI scales.

Verified that ignoring a sender suppresses their whispers and unignoring that sender restores delivery.

Verified login config downloads, cache reuse and repair, and timeout behavior after a stalled client.

Verified that an expired Crusade notice appears once and that clicks on its dialog do not move the player.

Verified password changes with a dot through character creation and world entry. Verified config page sizing and compared the downloaded palette with the developer database.

Verified dropping a worn weapon, equipping a replacement in the same hand, and picking up the dropped weapon.

Verified hair color wrapping and confirmed that rejected dye targets leave the dye in inventory.

Verified two-way chat, history, and whisper targeting in the running client. Recorded the remaining Text dialog checks and the TEST and PROD preflight results.

Reopened the Map dialog ticket after confirming that its coordinate text can extend beyond the visible parchment.

Verified that party rosters refresh after withdrawal, disbanding, re-forming, and changing maps. Recorded the live item config comparison.

Verified that a rejected Hero armor upgrade preserves its saved level, durability, and the Merien stones.

Verified all item ID mappings against live config data and confirmed special item coloring in the drop dialog.

Verified that +1 and +2 Merien armor retain their maximum durability after relogging. Recorded button centering measurements at all supported UI scales.

Verified long Text dialog scrolling and live NPC quest text alongside chat and Crusade notices.

Verified that newly received items occupy separate visible spots near the bag edge and keep their positions after logout.

Verified action-bar and panel sampling at the supported scales, including anti-aliasing seam changes.

Verified Hero Cape purchases and upgrade refusals. Reopened the ticket because one missing upgrade target is still referenced.

Verified unsigned palette IDs, untinted rendering for missing colors, and live item durability and exchange purity. Filed the duplicate exchange purity row separately.

Verified that the running server loads and alternates rotating notices and the client displays both messages.

Recorded live login-result checks and filed the rejected password change and display footer regressions.

Verified aligned text keeps its first glyph at supported scales. Recorded additional live dropdown and magic shop text checks.

Verified force-login confirmation and cancellation, and checked character creation and deletion against the live database.

Verified live event, chat, NPC dialog, level-up and Majestic stat text.

Verified all four Angelic pendant upgrades, Majestic point costs, the +10 cap, and the Merien stone refusal.

Recorded live NPC arrow captures and reopened the long item text ticket after Repair All omitted affixes.

Verified the Dark Elf and Crossbow Guard Tower arrow heights against real attacks and captured projectile frames.

Verified both Heldenian start and end modes, the active-war refusal, and the saved winner.

Verified that the Heldenian reward is paid once after the war and recorded a live Battle Field flag cleanup check.

Verified client text handling through login, character creation, shop and inventory paths, and long chat at two UI scales. Recorded the remaining comparison and attack timing gaps.

Verified Heldenian counts reach both battlefield clients during live play.

Verified that single-target magic damages enemy players during and after Heldenian.

Verified that the TEST and PROD release build entry point refuses TESTER_ONLY before compilation.

Verified the moved client systems through live quests, citizenship, a saved screenshot, login and skills, character rendering, map transitions, server news and chat. Recorded the vacant Type 2 battlefield gate cleanup.

Verified server logging after the shared text buffer removal through live startup, admin commands, Crusade and Heldenian.

Verified the three Windows server headers each compile and run with standard min and max, and the deployed server passes live startup and login.

Verified live block-list persistence and Command Hall text fitting. Reproduced the offline summon success notice without a saved location change.

Verified live client dialog opening, file paths and name tables across login, shop, items and NPC services.

Verified a bow shot and persisted arrow use at 12 columns, live config reload, City Hall and quest flows, and Guide Map clipping.

Verified unknown item fallback labels and artwork after a live config reload. Overloaded sales obeyed weight limits, but a valid one-way exchange did not open confirmation.

Verified moved server systems through real travel, config reload, Angel purchase, and equipped special ability activation.

Corrected the unknown item drop result. The amount prompt and request were observed live. The persisted stack reduction was unverified.

Verified unknown item sales and exchange quantity selection, including a truthful refusal when the recipient could not carry the selected quantity.

Verified the moved client and server entry points with persisted display settings, cold content sync, map transitions, notices, and live config reload.

Verified live server subsystem paths, including a City Hall play-mode round trip and real day/night updates. Recorded the Type 1 tower observations.

Reconciled four ticket checklists with their existing Windows and Linux build records and linked implementation commits.

Verified real Crusade Soldier assignment, Help and clean exit, and learned spell names with complete mana costs at scaled UI.

Measured live saves with zero unchanged child writes and exactly two writes for a moved potion. Confirmed its position after relog.

Verified live snowfall, projectile and spell effects. Measured that full-resource potion attempts preserved the individual inventory counts.

Verified moved client login, input, configuration sync and map handlers through live sessions and ordinary gameplay.

Verified right-edge bag counts, repeated and blank notice lines, unknown item banking, and persistence of recent player movement through a live Windows Ctrl-C shutdown.

Verified live motion rejection and reconciliation, plus moved event, NPC, map, spell, inventory and Crusade client paths.

Verified truthful stale character requests, blank name prevention in the client, and correctly persisted base and +1 Daggers from the live Blacksmith.

Verified inactive portal refusal, ordinary movement and save after refusal, and arrival through a working door. Verified that closing the Windows server console saves recent movement.

Verified that a live server accepts the legacy Apocalypse config and remains playable across the retired event window.

Verified real Windows and Linux shutdown signals persist online players and close databases. Measured a named missing-map startup failure and clean exit.

Verified protocol 20 exchange and offline summon on Windows, plus live Hoe equip and release and the Protection From Arrow aura.

Fixed offline summon so it updates only the resolved character's saved location and reports a failure when SQLite cannot write it. Verified offline and online summon in live play.

Completed the database text migration verification after the offline summon fix passed Windows and Linux compilation and live persistence checks.

Verified visible ownership and removal at the west-edge client pivot and successful live initialization at both map boundaries.

Verified a real server-initiated force recall from Aresden to Elvine, with notices, map initialization, and saved destination.

Verified large shop sale quote and payout consistency, no dropped Gold, and real stat allocation persistence. Filed the separate partial stack heading issue.

Fixed one-way trades for overloaded players and required both players to approve the current offer. Verified the trade and its safeguards with paired live clients.

Completed Windows and Linux build verification and recorded live trade evidence for the one-way exchange fix.

Verified manufacturing consumes the chosen materials in the submitted order and saves the crafted item.

Verified that an online Crusade participant receives the saved reward on the first map change, once only, and recorded the reordered crafting evidence.

Recorded the live Crusade payout and verified normal login and logout after deploying protocol 20 to the developer environment.

Measured live combat logout timing and interruption, Fire Ball camera movement, and native magic shortcut casting. Captured Item Creator and Tester map-list clipping states.

Verified that the Heldenian end removes occupation flags on all three marked maps and restores walkability on the two retested tiles. Checked normal Windows server console input editing.

Recorded the Heldenian cleanup verification and a successful developer reconnection after restoring the protocol 20 server. Verified a normal same-map quest acceptance during the follow-up.

Verified combat status logout refusals and recovery for hold, paralysis, and poison. Checked native operator console editing in the Windows and Linux servers.

Verified that eligible City Hall quest offers can be accepted and that an offer is refused if eligibility changes before acceptance.

Recorded the City Hall quest recheck and the verified limits of the private farming check.

Verified live party member removal, survivor notifications, and equal experience shares after the middle member disconnects.

Verified a real Crusade meteor strikes the loaded points, damages an unshielded structure, and reaches the defender with the full report.

Verified active Crusade role dialogs alongside the live civic hall, NPC, quest, and party checks.

Verified that a normal war-mode melee hit reveals an invisible attacker and recorded a separate peace-mode movement control.

Verified that a real expired resurrection offer is refused and leaves the character at the same death location.

Verified that a silent client still takes real damage after seven seconds under the stock disconnect timeout.

Verified live combat logout protection after a genuine connection timeout and confirmed a native Linux client login on the matched protocol.

Verified direct resurrection clears Pretend Corpse after a real death and allows immediate ordinary movement.

Verified the client subsystem smoke, including live music controls, casting hand restrictions, and Illusion appearance through a real equipment change and expiry.

Verified that Majestic strength changes and removal of a two-handed weapon immediately change the server-confirmed swing timing.

Verified exact item identity and counts across ground splits, bank operations, exchange, and Give. A withdrawal joined the offered stack without changing the quantity agreed for trade.

Verified the configured stat gain and live allocation at the cap, plus real startup refusal of invalid point ranges and incompatible stat settings.

Recorded live retention and reuse after expired arena tickets and applying dye removal to an uncolored item.

Verified the distinct spell-damage bonuses, improved mana saving, and the removal of the old melee bonus on the two staffs.

Verified that known manuals and a summon scroll refused in the arena remain available after use.

Recorded the live bowl waiting layouts, chat scrolling, historical Audio label comparison, and verified Heldenian flag placement and payout evidence.

Verified that Heldenian start removes an existing battlefield NPC, creates the expected event tower, and leaves the warehouse keeper in place.

Verified that a Type 1 Heldenian end removes a battlefield turret when the map is vacant and leaves an off-map keeper present.

Verified native character creation, appearance persistence through world entry, and cleanup of the disposable character.

Verified a fully populated native Chat History pane and display of a long map title through the shared client formatter.

Verified that an aimed bow click just outside the south range moves to the first legal tile and that the subsequent native shot lands from the boundary.

Recorded native refusal dialogs for normal character deletion and world entry after the selected character was removed.

Verified distinct native Dagger, Storm Bringer and bow reach boundaries against the same stationary target.

Recorded live bow affix and ammunition controls. Each allowed landed combination applied an effect once and persisted the expected arrow counts.

Verified matching native text throughout exact historical before and after clients at standard and fractional scales.

Verified native map initialization and persistence at the northwest and southeast edges.

Verified normal configuration handshakes, teleport lists, and party operations after consolidating server wire text handling.

Verified a full eight-player party on the developer server, including the roster shown by the client.

Verified complete long map titles and live aura rendering on the developer build.

Verified live arrow effects from Dark Elves and completed Crossbow Guard Towers.

Verified Start-button text centering by comparing the original and corrected clients at standard and 1.8x scale.

Verified dynamic map objects in live Heldenian flag and Crusade meteor events.

Verified that two Heldenian Rampart gates each display their configured facing.

Verified that failed local saves of item, spell, skill and NPC data produce warnings while the client remains usable.

Verified that a live Majestic stat change recalculates defense and releasing a two-handed weapon recalculates hit rating.

Fixed Watermelon crops so Hoe swings advance growth and harvest the crop. Verified that a full farm accepts a fresh seed after harvest and Crusade construction still completes.

Verified weapon poison applies on a permitted landed hit and stays off on a miss or a friendly attack prevented by Safe Attack.

Verified account login, character creation and deletion, and a normal password change on the running game.

Confirmed live that a Poisoning bow and Poison Arrow apply one poison effect without stacking their strengths.

Verified that Triple Energy Bolt uses each target distance to set its sound volume.

Verified holiday lights clear when ordinary daytime or nighttime resumes while normal snowfall continues.

Verified that starting Heldenian removes a leftover battlefield flag and leaves its tile walkable.

Live warehouse checks confirmed that Enter keeps an item slot locked until the deposit reply and that a refused deposit leaves the stack available for retry.

Live party checks verified withdrawal, declined and accepted rejoin requests, and reuse of the party ID after disbanding.

Live fishing verified that the rare Dagger +2 reward is a base Dagger with a +2 instance value, including after relog.

Live skill checks confirmed that the Farming Manual teaches and saves Farming mastery while consuming the manual.

Live player exchange verified normal transfer and a fully zero-filled reserved name field in the inventory completion message.

Live Guide Map checks verified that the minimap respects a smaller enclosing clip and restores it for the surrounding controls.

Live checks verified warehouse withdrawals and normal item and spell shortcuts after the client index bounds fixes.

Live checks verified normal client map loading, movement confirmation, and ground item lookup after the bounds fixes.

Live character checks confirmed valid appearances persist and older out-of-range appearance values normalize on login and stay corrected after relog.

Live account checks verified normal account and character setup, password changes, and local refusal of a short proposed password.

Live combat and event checks verified normal armor wear, target lookup, and Heldenian tower spawning after the server bounds fixes.

Live checks verified a real Pick Axe critical mines at the allowed two-tile limit and normal Fishing Rod catches still work.

Live checks verified that authenticated clients still enter the world with both cold and warm game-data caches.

Live teleport checks verified an unavailable exit keeps the character on the current map and the saved position survives relog.

Live combat verified the authored no-attack rectangle includes its final row and that damage resumes one tile outside it.

Live save recovery verified that a failed logout save blocks re-entry until a retry succeeds and preserves the new position.

Live checks verified admin invisibility remains effective for nearby players during movement and relog, and ordinary visibility returns when disabled.

Live reconnect checks verified a failed save refuses the new connection and preserves the original character session until it can save normally.

Live map checks verified ordinary ownership, movement and chat rendering, including a pre-existing corpse on fresh map entry.

Live checks verified an online character is protected from deletion and retains its original owner through normal saving.

Completed the live dialog clipping sweep, including wrapped Crusade Job text and the three-row Character Info layout.
- **HH-0499:** the world map loader passes each map name with its full length, so a name with an embedded NUL is refused at boot instead of being cut to another map's name.
- **HH-0648:** long item tooltip rows wrap at word breaks with the continuation indented, so gem absorption lines no longer run off the screen.
- **HH-0442:** the Heldenian command hall hire links give the owner-bound summon scrolls (875-880) for construction points, refused when points are short and charged only once the scroll is in the bag; its teleport rows send the Heldenian teleport; both work only in your own command hall. Flags are made from items 247/248, at most 12, and the page says 3 EK per flag (d-146).
- **HH-0651:** the server can admit a local bot program through a loopback-only bot socket (off by default; bots.enabled, port 9909) with a challenge, an HMAC handshake and an owner-only secret; bot- accounts exist only there and are refused on the normal ports (d-152, d-158).
- **HH-0652:** new bot host program (sources/bot_host, Windows and Linux): generates bots.json and bot-names.json (1000 names) under game/server/bots, handshakes with the server's bot socket, creates or reuses a bot-NNNNNN account and level-1 character, enters the game, idles and logs out with its position saved (d-147 to d-158).
- **HH-0653:** the bot host reads the .amd tile maps and world.db (read-only), finds paths with A*, walks at a real client's pace and goes through doors, so a bot crosses a map and changes maps without refusals (`--walk-test`).
- **HH-0659:** level-up gold follows 2.20: 100 gold per level-up up to level 5 and 300 at levels 6-20, instead of 100000 (d-161).
- **HH-0659:** level-up gold is now a server.json setting (level_up_gold: enabled plus max_level/gold bands, default 2.20's 100 then 300 up to level 20), and it is actually paid: check_level_up always reported no level gained, so no level-up gold was ever given (d-162).
- **HH-0654:** the bot host runs many bots at once with the number online following a sine wave (bots.json population), staggered human-like logins, a home town per bot, door-chain routes across maps, and a leaving bot finishes its task and logs out inside a town or farm building after standing 11 s unhurt (never barracks); deaths restart; a 64-bit clock, drain and forced shutdown (d-149, d-159, d-160).
- **HH-0663:** the bot brain's foundation: each bot reads its own character (stats, HP/MP/SP, gold, bag, bank, spells, skills), keeps a fixed personality and warrior or mage build (also used when creating its character) and a per-bot memory file, and a fault in one bot is contained (three in an hour bench it) so the host keeps running; --brain-check and a progress CSV (d-163, d-164, d-165).
- **HH-0664:** bots hunt: they pick level-appropriate prey on the farms and the default map (arefarm stone golems avoided), swing at the weapon's own pace with jitter, loot only their own drops, and follow first-strike courtesy (whoever struck first keeps the monster; never a player's kill or drop). They retreat or fight back when hurt, give up on monsters they cannot damage (0-damage absorb, dry swings, overlong fights), equip a usable weapon when bare-handed, and leave the hunt promptly to log out indoors when the population drains. Live: 10 bots, 0 speed refusals across four runs; level 1 to 9-12 in about 40 minutes (d-159, d-163, d-164).
- **HH-0665:** bots spend level-up points by a personal warrior or mage stat plan (weapon and spell milestones first, varied by personality, in natural batches after a level-up) and, from level 5, walk to their home town's city hall and join it; the request is only ever sent from inside the home city hall. Citizens no longer hunt on the other town's farm. Bots fight back when hit while walking to the city hall or wandering. Live: 9 bots joined their towns, 46 stat batches with 0 refusals, player.db stat totals match 70 + 3 x (level - 1) (d-159, d-161, d-163, d-164).
- **HH-0666:** bots look after themselves: they drink health, mana and stamina potions and eat at thresholds set by their caution, flee and read a recall scroll when outmatched, rest to regenerate, wait out poison before logging out, treat giant ants as dangerous below level 4, and remember where and to what they died (decaying over about 12 hours of play) so their next spot avoids it. Live: 15 escapes with 4 recalls, 47 health potions in 25 minutes; deaths per bot-hour fell about tenfold from the first hunting runs (d-159, d-163, d-164).
- **HH-0662:** arefarm's random monster generator is on, as in 2.20 (both farms have it there).
- **HH-0667:** bots run town errands like players. When the bag fills, gold piles up, supplies or food run out, a weapon wears or breaks, or a better weapon is affordable, a bot walks to its town. There it sells loot at the blacksmith and shop, repairs, buys and equips a better weapon and armour (reading the weapon's manual first), stocks potions and food, and banks gold and attributed items at the warehouse. Hungry bots go at once. Every threshold is in bots.json (d-167).
- **HH-0675:** bots run like players (d-171): every step is a run unless running wouldn't make sense. They walk when invisible, when sneaking, when tired (stopping and resuming at stamina shares set by their caution), for the last step or two to a counter, door or target, and at the end of some strolls. A fleeing bot always runs. Run pacing never goes below the server's honest minimum (296 ms, 364 frozen). Bots remember goals they could not reach and pick another. Live: 16 bots, 20 minutes, 14,256 steps, 42% of them runs (the rest stamina recovery and short approaches), 0 too-fast refusals, 0 deaths, unreachable-goal repeats down from 6 to 1. Live: 20 of 20 errands done with 0 failed stops in 30 minutes (16 bots), 69 items equipped, 1 death; a 15-minute rerun had 0 deaths (d-159, d-163, d-164).
- **HH-0673 (part):** PvP closer to 2.20 (d-169): killing an innocent traveller now counts as a PK, a hunter's damage-move spells hit no player outside crusade, crusade kills give exp = reward and war contribution = 5 x reward, a deathmatch crusade kill no longer counts twice, and a PK killer with too little exp drops to 0 instead of wrapping to a huge value. Jail, drop and town-protection rules wait on a ruling about which 2.20 region build applies.
- **HH-0673 (rest):** PvP follows the 2.20 USA build (d-170): a PK is jailed only on a map of the killer's own town, decided by side (now including aresdend1, elvined1, huntzone3 and huntzone4); players cannot hit their own side's innocents inside their own town (melee, spells and dash attacks); "own town" counts every map located in the town, as in 2.20. Civilians cannot be poisoned or frozen by spells or lose their invisibility, and support spells between Civilians and Combatants follow 2.20; travellers cannot be poisoned or frozen by spells either. A Civilian and a Combatant of the same town count as the same side when one kills the other.
- **HH-0676:** `/online` opens a wide dialog listing online players in three columns: Aresden, Travellers, Elvine. The server sends a full list at most every 30 s and pushes join and leave updates in between, except in the 2 s before a refresh. Opening the dialog again shows the cached list without asking the server. A GM with GM mode on gets a formatted hover (map, coordinates, vitals, level, stats), and a click opens a teleport question fixed over the dialog's centre that runs `/goto`. Players see GMs only when the GM is not admin-invisible; GMs see each other, marked "(invisible)" when hidden. The GM tag appears before a GM's name in the chat, the chat history and the list only while GM mode is on and the GM is visible. Protocol 21 (d-173). Timings are in `server.json` (`online_cooldown_ms`, `online_delta_quiet_ms`).
- **HH-0680:** F11 toggles dialog transparency again, as in 3.82 (Ctrl+W still works); screenshots moved to Print Screen, on every screen and over overlays (d-176). Every in-game dialog frame now follows the transparency setting at one alpha, read in the shared frame helpers: 42 of the 48 dialog files (the other 6 have no frame), up from 8. Text, labels, dropdown and scroll-arrow text stay opaque; login and connecting notices stay opaque.
- **HH-0679:** `/spectate <name|next|prev|leave>` lets a GM with GM mode on watch any player's game exactly as they see it, without control: the action bar becomes a cycle bar (previous, name and side, next, leave), and the target's inventory, character, skill and spell sheets open read-only. The server mirrors the target's stream and admits only ping, server time and `/spectate` from a spectating GM. The GM's body stays put, hidden and protected, with its invisibility restored on leave. It is silent to the target, whose whispers are shown. A GM cannot watch a higher admin rank (d-177). The target logging out moves the GM to the next player; GM mode off, a GM teleport or a disconnect ends it; an open exchange is cancelled at the start; leaving restores the GM's own party, whispers and lists.
- **HH-0681:** a Hotkeys tab in the System menu lists every game hotkey by group. Click a key and press a new one to rebind it; a key already in use offers Swap or Cancel; reserved and fixed keys are refused; each row resets to its 3.82 default, and Reset all restores them all. Bindings are saved in `settings.json` (only changed ones) and apply at once. While typing in chat, every hotkey and all world clicks are blocked; only the chat box and open dialogs take input (d-178). Shortcut notices name the key actually bound.
- **HH-0669:** bots travel to hunting grounds that suit their level and learn which spots pay. A catalogue of 615 spots is built from world data (spawn areas and 50-tile random-spawn cells); each spot's exp/h estimate blends with what the bot measured there, with a curiosity bonus. Danger counts every monster that can reach a spot, deep trips need potions to fight back out, bots leave deep maps when supplies run low (reading a recall scroll), and visits that end in a death or an escape cut a spot's score. William teleport trips for level 40+ citizens. The old fixed spot list is removed (d-049); every setting is in bots.json `travel` (d-167). Live (16 bots, 30 min): hunts spread over elvfarm, 2ndmiddle, arefarm, the barracks and town; 4 deaths (a first build had 13).
- **HH-0679 (fixes):** spectating a player whose bag had an empty slot before later items no longer leaves a black world: the spectate snapshot sends such slots as empty entries, so the map, bag, skills and sheets load (login still sends packed bags). A bare `/spectate` starts on the first player the GM may watch (`next` while watching). Starting a watch turns on admin invisibility through the same path as `/invis`, and leaving restores the earlier state; a GM whose rank may not use `/invis` cannot start a watch (d-180). While spectating, the action bar stays with the combat orb, crusade icon and super-attack count hidden (clicks there do nothing); its gauges, map line and menu buttons show and open the watched player's data; the cycle dialog sits just above the chat line (d-180). A spectating GM can rearrange the watched player's bag and pick up their equipped items to look at them, on the GM's screen only: nothing is sent, nothing is unequipped, and the next snapshot shows the real layout (d-180, d-181). Gameplay hotkeys (F2/F3, cast, special ability, combat and safe-attack toggles, force attack, potions) do nothing while spectating. Starting, switching or leaving a watch no longer prints a false "Converted to attack/peace mode." notice.
- **HH-0684:** client archive packing is incremental per entry: each `.hba` gets a `.hba.entries` sidecar of source hashes, and a repack copies unchanged entries' compressed bytes from the previous archive and encodes only new or changed ones (byte-identical to a full pack; `--full` forces one). A codec or format change invalidates reuse. Measured: unchanged packs take 0.1-0.5 s instead of 2-5 s; the hash pass costs about 0.9 s over the tree.
- **HH-0688:** every bot has an intelligence from 0.0 (a new player) to 1.0 (perfect play), drawn per bot from bots.json `personality.intelligence` (default 0.3-0.9); one shared curve (`intelligence.peak_mistake_chance` 0.35 x (1 - intelligence) ^ `curve_exponent` 2) drives every deliberate mistake, with no per-aspect settings (d-182). Mistakes: the next-best target (never leaving an attacker unanswered), a late potion, the next-best spot, walking instead of William's teleport, a forgotten restock kind (never health or food), one stat point moved within the plan, a weaker affordable spell, and a wrong turn on long walks that avoids danger zones, doors and teleports (`wander.detour_*`). At 1.0 play is unchanged. Each mistake is logged at debug as `mistake <kind>`.
- **HH-0686:** bots avoid being surrounded. They track monsters next to them and monsters closing in (read from monster moves), prefer targets at the edge of a group (a target's value falls with its nearby idle monsters, and a pull that would bring a pack is skipped when a lone target exists), back off 2-4 tiles to a sheltered tile when more than 3 - 2 x caution attackers stand next to them, and break off early, walking 8 tiles clear of the pack and of other monsters, when attackers plus closers reach 5 - 2 x caution; three break-offs in 5 minutes leave the spot. A monster hitting the bot is always answered. How well a bot does this scales with its intelligence (missed closer, late back-off, pulling from inside a pack). Every setting is in bots.json `pack` (d-167); debug lines `pack: ...` and a per-hunt `pack summary:` measure it.
- **HH-0670:** bots chat, party and trade like players (d-172, d-179). Shouts and the odd local line come from a hoster-editable `bot-chat.json` (written to the bots folder on first run, like `bot-names.json`), filled from the bot's real bag, needs, map and level: items for sale, items wanted, looking for a party or help. Bots answer whispers and lines that name them (greeting, price, party, trade), after a natural delay, with per-sender and global rate limits so bots never loop; output is sanitised printable text that can never start a command. Bots ask nearby players and bots to party (the accepter leads), accept by sociability, and leave on a spot change or logout; holds for social replies are capped per window. Trades take gifts and fair deals: value is the item's price scaled by wear, attributes, rarity from drop chances, and more if the bot would use it; two hard floors (what the bot gives is never below what a shop pays a citizen for it, and what it receives must be worth at least that at a shop) stop resale exploits; the bot confirms only the offer revision it valued. Mistakes scale with intelligence (a misread intent, a slightly low price above the floor). Settings in bots.json `chat`, `party`, `trade` (d-167).
- **HH-0670 (party fixes):** the server refuses a party ask (and cancels a trade) with anyone in combat mode, and hunting bots fought almost constantly, so bots never partied. Bots now put their weapon away between fights after a short idle (about 70%, by sociability; never while threatened or in a danger zone; `hunt.sheathe_*`); a party check that falls mid-fight waits for the first free moment; players of the other side are skipped. When the only nearby player is armed, a bot whispers an invite from `bot-chat.json`, sheathes and waits for the ask back (`party.invite_*`); when two bots invite each other the lower name asks; one invite per target per 5 minutes host-wide; a real player who whispers party text always gets an ask. Social holds are capped per window, extend rather than overwrite, and refund unused time.
- **HH-0687:** mage bots fight like mages. Only a wand-class weapon in the right hand allows casting (our gate and 2.20), so a caster's hands hold its best wand or nothing, checked every 3 s; a melee weapon comes out only in a fight with no mana and no mana potion and goes away once it casts again, never per cast. Out of mana, a caster waits up to 2 minutes for MP before picking a new monster (still answering hits). Casters buy the best wand they can wear and afford at the blacksmith (keeping the price of a due spell), never sell a wand, and never rebuy one the server refused. Casters rank hunting spots by their best spell's kill cost against full MP plus potions, falling back to weapon ranking when no spot is open by spell. Mistakes scale with intelligence: keeping the weapon out a while, buying the next-best wand. Settings in bots.json `magic` (d-167).
- **HH-0689:** spectating no longer prints "Heal" in the event list on every swing of the watched player. The client read a swing's attack type (a plain swing is 1) as a spell number (spell 1 is Heal); the branch had no original counterpart (the 3.82 client logs nothing on one's own swing) and only ran for a spectating GM, so it is removed.
- **HH-0690:** on the Hotkeys tab, every key field (bindable and fixed) is right-aligned against the pane edge with its key text centred; the Reset button sits just left of its field with a clear gap from the labels. "Editing in Chat" reads Ctrl+C/V/X/A.
- **HH-0691:** in the /online list, a GM viewer sees an admin-invisible GM with the GM tag as well as "(invisible)" (d-183). Players still receive nothing about invisible GMs; the chat tag rule is unchanged.
- **HH-0681 (fixes):** System menu footer text is clipped before the first footer button, so Reset All no longer covers "Changes apply at once" (and Revert no longer covers "Display change pending"); the heading rule stops short of the scrollbar; the mouse wheel scrolls 4 rows per notch in the System and Debug menus, as in the Online List and Chat History.
- **HH-0668:** mage bots learn spells at the wizard tower in a set order (while they can afford them and the cast chance is good enough) and fight with them: they pick the best spell per monster, keep a cast distance, free their hands, put up a shield, heal by spell between fights, recall by spell when they have no scroll, and fall back to their weapon when out of mana. Warrior bots learn no magic, since the server refuses casts with a weapon or shield held. Casts are paced within what the server accepts. Every magic setting is in bots.json (d-167). Live: two runs of 16 bots (25 and 20 minutes), 19 spells learned, 244 kills by spell, 0 refused casts and 0 server cast-pacing refusals; after the review fixes, interrupted casts fell from about 27% to 16% of attempts.
- **HH-0688 (low end):** intelligence now sets how big a mistake is, not only how often: one shared size curve (1 - intelligence) ^ `intelligence.size_exponent` (default 1.5) grows every mistake from its mild form to a new player's (d-182). Near 0 a bot picks any valid target, dawdles after a kill, picks riskier spots (never past the level, depth and recall rules or near a remembered death), misses closing monsters, drinks late and holds its potion lower, forgets more on restock and buys fewer health potions, misplaces stat batches within its build, casts weaker spells longer, lingers with a melee weapon and takes longer detours. It still drinks at its normal reaction time when the monsters next to it could kill it. At 1.0 play is unchanged.
- **HH-0693:** bots notice ranged attackers. Any NPC that swings at a bot's tile, at any range, counts as its attacker for `escape.attacker_memory_ms` (default 3000), for threat, potions, escapes and fighting back (one window everywhere). An escape runs from that attacker, else from the nearest monster, else any way off while hits come; a hit during the recall wait (the server refuses a recall within 10 s of damage) starts another leg, and a boxed-in bot retries a leg every `escape.leg_retry_ms` (250). Seen when a YW-Aresden (attack range 3) shot a bot that counted threat 0, fled 0 legs and stood until it died.
- **HH-0672:** bots pick their own PvP fights, as players do (d-168), under the 2.20 USA rules (d-169, d-170). Each bot has an aggression trait; it weighs level, gear, HP seen in the last `pvp.damage_window_ms`, numbers on each side and its record against that player, and attacks only lawfully: an enemy citizen, a criminal, a fight zone or a battle map; never in a shop, a no-attack area or a jail, never a party member, GM, Civilian, an innocent traveller in town or its own side in that side's town. It answers an attack by fighting or running by the odds (fighting when cornered), and counts a player's swing only when the rules let it land or its HP fell (not to poison), so harmless swings in town do nothing. It remembers who attacked or killed it (grudges in the brain file, fading after `pvp.grudge_memory_hours`) and loots only its own victim's drop. bots.json `pvp` (33 keys): `start_fights` and `attack_bots` on, `allow_crimes` off by default.
- **HH-0695:** bots keep out of range of hostile units they will not fight: enemy war units (YW/YY/XB/XW/XY) and guards that would attack them, judged by the server's own targeting rule (enemy side, deals damage, searches for targets; own guards only while criminal). Each unit's zone is its search range plus `hazard.margin_tiles`; paths plan round zones, prey and tiles inside one are skipped, a bot walks out when a unit closes (hunting, travelling, logging out or escaping), never starts PvP inside one, and a door held by a unit is waited on (`hazard.max_door_waits`) without counting as a route failure. A criminal bot runs no town errands. Keys in bots.json `hazard`. Below intelligence 1 a bot may judge a zone smaller, never below the unit's attack range plus one.
- **HH-0698:** the bot thought stream. Every bot keeps its last `thoughts.buffer_size` (500) thoughts in memory: readable lines of reasoning, choices with every option's score, the pick and the runner-up (spot, hunt target, PvP target), and questions for tuning (close choices, repeated server refusals, an escape from a beatable threat or one that ended in death, a task failing `max_task_failures` times, an unknown NPC or item, every report candidate). The bot host serves them on 127.0.0.1:9911 only (`/thoughts`, `/questions`, `/bots`, `/save`), refuses browser requests and non-loopback Hosts, and writes to disk only on `/save` (30 s cooldown). Query with `.claude/tools/thoughts.py`; settings in bots.json `thoughts`. The `task_failures` report-candidate line now also names the position and the last task.
- **HH-0697:** bots no longer die boxed in, standing still. A hunt that ends no longer cancels a walk away from a pack; with few free sides (`pack.box_in_free_sides`) and several attackers next to it (`pack.box_in_min_adjacent`) a bot walks out, in a defence too, and once ringed it fights the weakest adjacent attacker until a side opens or recall is allowed (re-picking after `max_dry_swings` dry swings). An escape leg that cannot take a first step fails at once instead of waiting 15 s, and a ringed escape breaks out the same way. A box-in marks the visit, or the spot just left, as a bad end.
- **HH-0700:** travelling bots no longer loop on prey they cannot reach or that is not worth it. On the spot's map but more than `hunt.detour_from_spot_tiles` from the spot, prey worth less than `hunt.detour_value_floor` of the spot's prey is passed over unless it attacks; prey at the edge of the server's view (`hunt.view_edge_tiles`) is skipped, so the pick range is now 11x8 tiles; a target lost before any swing marks its place and nothing near it is picked for `hunt.lost_place_cooldown_ms`; the thought stream asks a `target_loop` question when targets keep being lost. Seen when a level 41 bot spent 8.6 minutes picking slimes and cats in a fenced pen on elvfarm.
- **HH-0696 (d-187):** btfield's random spawns (monster level 20) no longer produce a YW-Elvine crusade war unit on about 5% of rolls; that roll now spawns a Beholder, the entry the stale id 53 replaced.
- **HH-0701:** a bot leaving its spot is no longer hit to death on the walk. A walk away from an attacker is capped at `hunt.flee_walk_max_tiles` (raised to `pack.disengage_tiles` if lower) instead of crossing the map; while a hunt wraps up the bot keeps scanning and turns to fight a beatable monster that hits it, from next to it or from range, in the walk or the pause before it ends (a slip turns late, up to `hunt.chaser_late_ms` x2); potions are chosen as in a fight while it is being hit. Also from HH-0700: a skipped lost place is counted only after the other pick checks pass.
- **HH-0702:** bots escape and drink before burst damage, not after. A bot that loses at least `escape.burst_min_share` of its HP within `escape.burst_window_ms` while something can still hit it foresees the next `escape.burst_lookahead_rounds` rounds (the measured rate, floored by the threat of what is next to it and closing) and weighs that foreseen HP in the escape, the health potion and the lethal test. Small hits arm nothing, and a burst disarms once the attacker is gone. A look-ahead of 0 restores the old rule. Slower bots may misread the burst once per episode (d-182). New thought lines: "runs early", "drinks early".
- **HH-0703:** bots now know which monster's spell hit them. The bot host reads the server's magic event (caster tile, target tile) and marks the caster, never a player's cast or a spell aimed at someone else beside the bot (`escape.cast_hit_radius_tiles`). A defend or a travelling hunt fights monsters hitting it from range; a hitter it cannot beat makes it escape after `hunt.unbeatable_hits_before_escape` hits within `hunt.unbeatable_hit_window_ms`, and the walk away goes past the attacker's search range (`hunt.defend_retreat_tiles`). A travelling hunt answers real hitters only (`hunt.travel_hit_grace_ms`), and a route escape books its target spot as a bad visit. Seen as helhound and cyclops deaths with "threat 0".
- **HH-0704:** a bot resting after an escape no longer walks back toward what it fled. Its settle legs and rest shuffles never take a tile closer to the last attacker (or, with none seen, to where the escape started) than where it stands; with no such tile it rests in place. The remembered threat is dropped on a map change. Seen when a warrior with no potions or scroll fled a stone golem on dglv2, then walked back into it to rest.
- **HH-0705 (HH-0699 P1, d-186):** the bot host has a shared pool per faction for what bots learn together: spot, death, hazard, box-in and route-leg records that fade on a saved pool clock, with caps. It is saved to `bots/shared/<faction>.json` (atomic write, a bad file moved aside, files over 8 MB refused) under a lock file with a heartbeat, so a second host runs read-only. New `shared` section in bots.json. Bots do not read or write it yet.
- **HH-0713:** saving the bot host's shared pool no longer stalls every bot. At full caps (about 3 MB per faction) an upkeep took 3.5-4.2 s in Debug; it now takes about 65 ms in Debug and 12 ms in Release. The pool is written by a direct JSON text writer instead of a JSON tree, and an upkeep saves only one changed faction (the one tried longest ago, so a failing file cannot starve the other); the final save still writes both. A name that is not valid UTF-8 is saved with U+FFFD instead of making the save fail.
- **HH-0712:** escaping bots no longer run back toward what they fled, and no longer stand still when there is nowhere to run. Every flight leg after the first ends no closer to the attacker seen this tick (else the escape start) and no closer to the escape start; a defence's walk-aways and pack back-offs keep the same bounds, while walking out of a guard's zone stays unbounded. An escape with no flight tile fights back what it can beat, or, too hurt for that, breaks out without counting it as a box-in and retries a leg every `escape.leg_retry_ms`. A hitter on an adjacent tile is judged even inside a danger zone, and a hunt drops prey that moves into one. Seen when a warrior's second leg led back to a troll, and a mage drank its last potions with 0 legs.
- **HH-0720:** the online list's hover tooltip shows a map's display name (Middleland) instead of its internal name (middleland).
- **HH-0716:** the server and the bot host log performance lines. The server, every `perf.report_seconds` (server.json, 60, 0 = off), logs tick time, pass time, late ticks (gap over 40 ms) and the npc, message and force-recall split as min/avg/p95/max. The bot host, every `perf.report_seconds` (bots.json, 30), logs request-to-reply latency per kind (step, swing, pickup, precast; timeouts not counted), brain update time and gap, the gap between one bot's decisions (a task given), and the population update against its 20 ms tick.
- **HH-0719:** the spectate bar has an Auto-cycle checkbox (off by default, cleared on each spectate start). While checked it moves to the next watchable player every 2 minutes, the same as `>`; `<` or `>` restarts the timer. The bar is 18 px taller and still sits above the chat line.
- **HH-0723:** `build_archives.py` rewrites a stale pack manifest from the tree and names it (commit it with the asset change) instead of refusing to pack. `--check-manifests` keeps the refusal; non-Debug builds pass it, since they need a clean tree.
- **HH-0724:** Spectating no longer pops up the watched player's party, trade, resurrect, NPC talk or shop-quote dialogs (dropped on the server and the client), and bag items the spectator moves go back to the real layout on reopen. Showing those events as the watched player's is HH-0726.
- **HH-0725:** `tools/bot_dashboard/serve.py` serves a live bot metrics dashboard on 127.0.0.1:18560: exp/h, levels, population, kills and deaths, the best exp/h spots and visits, response times and refusals, server and bot host perf, report candidates and the thought stream, pushed over Server-Sent Events. Read-only on the logs.
- **HH-0727:** Poisoned bots cure at once, drink health potions before deciding to run (they still run when HP is tiny and the threat could kill), and after an escape heal and go back: drink if they hold potions, take a heal trip to a shop within `heal_shop_max_doors`, and rest only when no shop is near (d-192, d-193). Bots restock below 2 health potions or 1 cure. New `bots.json` keys under `escape` and `errands`.
- **HH-0721:** The server main loop runs on a 20 ms deadline (`tick_pacer.h`) instead of 20 ms since the last tick, so it no longer drops to about 31 ms on Windows timer granularity (test: 1,920 to 2,990 ticks a minute). New `tick.max_catch_up_ticks` in `server.json` (default 2).
- **HH-0735:** Bots write their reports: every report candidate becomes one deduped JSON file in `bots/reports/`, named by kind (game_bug, bot_bug, exploit, balance), counts updated in place (d-156, d-174). New detectors: server refusals by reason, unanswered requests, map/terrain mismatch, exp or gold far above the norm. One host per reports folder (a killed host's lock is taken over). Keys under `reports` in `bots.json`. The bot host loop runs on a 20 ms deadline too (HH-0721, `population.max_catch_up_ticks`).
- **HH-0735 (follow-up):** The reports lock is checked before every write and at each heartbeat; a host that loses it stops writing and waits, and a refused host retries at each flush instead of staying off. Process liveness now agrees on Windows and Linux (a finished or zombie process counts as gone, d-194).
- **HH-0744:** Bots' shared pools are writable again right after a bot host restart: the shared lock records its process, and a lock whose process is gone is taken at once instead of after 10 minutes (Windows and Linux alike, d-194). The reports lock never writes over a lock that only failed to open.
- **HH-0736:** A boxed-in bot no longer re-picks the monster it just left every 30 ms: a left monster is taken again only when nothing else it would fight is next to it, with a fresh fight clock; a left monster stays skipped for a cooldown (`pack.leave_cooldown_ms` 20 s, `pack.leave_cooldown_pack_ms` 45 s after a pack leave); a bot boxed in for `pack.boxed_recall_seconds` (30) reads a recall scroll; the unkillable report fires once per leave.
- **HH-0737:** Bots out of health potions restock urgently when they can afford one (`errands.score_no_potions` 0.9), carry a recall scroll from level 10 (`errands.recall_min_level`) and keep it out of trades and ads, and avoid dangerous spots while potionless (`travel.no_potion_danger_factor` 0.3, falling back to the normal limit when nothing is open); an errand that leaves them potionless backs off instead of repeating every 3 minutes.
- **HH-0739:** Bot mages stop losing half their casts: they step back before a precast when a monster is next to them or will reach them before the cast lands (not from their own target at casting distance), keep more distance when they are often interrupted, never cast attack spells from a no-attack tile, and their kill-time estimate counts only casts that land. Keys under `magic` in `bots.json`.
- **HH-0742:** Precise 20 ms ticks on Windows and Linux alike (d-194): a shared `sleep_until_precise` uses a high-resolution waitable timer on Windows and `clock_nanosleep` on Linux; the server and bot host loops wait on it. Measured over 1,000 ticks: Windows gap p95 31.6 ms before, 20.4 ms after; Linux 20.1 ms.
- **HH-0738:** Escaping bots with no recall scroll walk toward town, away from monsters, before resting (`escape.rest_safe_tiles` 14, `rest_haven_seconds` 120); a resting bot hit below `rest_defend_min_share` (0.4) runs again, at most `rest_reflee_max` (3) times, then defends; the died-during-escape question names the real causes (poison, no potions, no recall, the attacker) and blames hunger only at 0.
- **HH-0740:** Bots stop walking up to targets they then leave at 0 swings: each candidate is checked for an angry pack or a retreat before the pick, prey another player is nearer to is left to them (ties go to the lower id), chases stop `hunt.leash_tiles` (12) past the spot and repeated lost targets send the bot back to the spot centre, and crowded spots rank lower (`travel.crowd_penalty` 0.6) so bots spread out. A spot that stays blocked ends the visit after the no-prey timeout.
- **HH-0734:** Bots judge loot properly: they keep and equip gear upgrades they can use (skill at least half their current weapon's, never an item the server refused), keep quest items such as the ancient stone pieces (a total cap) and bank them, carry anything a shop pays for while the load is light, and sell the rest at the next errand. A drop they chose to leave is not judged again for 2 minutes. Keys under `errands.loot` in `bots.json` (the old hard-coded 20 gold per stone is `sell_bar_per_stone`).
- **HH-0728:** Bots idle less (d-193): any rest ends after `escape.rest_max_seconds` (45; not a poisoned or logout rest), then for `escape.rest_pause_seconds` (90) a bot that can pay at a shop goes there instead of resting again; a bot with no health potion rests only when its shop door is more than `escape.rest_shop_tiles` (100) away or it cannot pay; mana waits default to 30 s (was 120); every rest or mana wait over `idle.log_seconds` (20) logs an `idle` line and counts in the progress CSV (`idles`, `idle_s`).
- **HH-0729:** Bots judge a spot's monsters before travelling, with the same test they use on arrival: from level `travel.spot_gate_min_level` (10) a monster whose best hit is over `spot_max_hit_share` of max HP or whose kill costs more than `spot_max_kill_risk` of it is refused, and a spot where such monsters are `spot_strong_kind_share` of the mix is closed (a last-resort pass with the gate off keeps every bot placed, and that visit hunts ungated). Deaths now weigh map-wide: a death by a kind counts `death_map_kind_share` (0.5) against every spot on that map with that kind, a far death `death_map_share`, and deaths `death_level_band` levels below count `death_old_level_share`. Gate defaults are loose for now (live tuning).
- **HH-0732:** Bots no longer read a recall scroll the server refuses: they track the server's 10 s recall lock after a hit (`escape.recall_lock_ms`, poison ticks excluded) and after any refusal, and no task reads a scroll while it is up. A bot leaving a hunt waits out a lock with at most `escape.recall_lock_wait_max_ms` (4 s) left, else ends without recall; a leaving recall that cannot be sent gives up after `escape.recall_try_max_ms` (3 s).
- **HH-0731:** Bots repair before a weapon breaks: a melee weapon below `errands.repair_below_share` (0.3) of its durability plans a blacksmith trip (urgent below `repair_urgent_share`, 0.1), paid without touching the potion budget unless it is nearly broken; at the blacksmith anyway, anything below `repair_opportunistic_share` (0.5) is repaired. `weapon_worn_share` is gone (merged).
- **HH-0733:** Bots spend level-up stat points within `stats.spend_grace_seconds` (30), even mid-fight (the busy hold could keep them for 6 minutes), never while dead; a refused request retries after `refusal_retry_seconds` (20), slowing to `refusal_slow_seconds` (300) after `refusal_slow_after` (3) refusals instead of locking out for the session. The spend pacing, answer timeout and quiet-after-hit values are now `stats` keys in `bots.json`.
- **HH-0730:** A spot visit counts as a bad end only for a real failure: a death counts 1, a flight or ring that cost `travel.bad_end_hp_share` (0.5) of max HP since arrival, or `bad_end_pack_breaks` (3) pack break-offs in one visit, counts `bad_end_flight_share` (0.5); anything else counts 0 (it was any flight or break-off, 92% of visits). A death or ring after the visit closed adds only what was not already counted.
- **HH-0718:** Bots run until they are out of SP (d-190): the gait defaults no longer stop at a tired share or walk the last steps of an approach or arrival. Mages learn Staminar Recovery (23) and Great Staminar Recovery (28) and cast them on themselves below `magic.stamina_cast_sp_share` (0.2) when nothing threatens them, holding their walk for the cast; about `brain.personality.road_stamina_potions` (30%) of bots drink a revitalizing potion on long walks below `travel.road_potion_sp_share` (0.1), keeping `road_potion_keep` (2) for curing, and buy `errands.road_potion_extra` (3) more. A caster now only ever drops its own precast.
- **HH-0748 (step 1):** Mages learn Lightning Arrow (37) and Triple Energy Bolt (47) (d-195). When two attack spells need the same number of casts to kill, the harder hitter wins as long as MP covers `magic.thrift_below_cover` (1.5) times its cost; below that the cheaper spell wins as before.
- **HH-0748 (step 2):** Mages no longer drop to Magic Missile when a target is inside an area spell's reach (d-195). They step back to `magic.area_cast_distance_min` (3) first; when they cannot, they ground-cast at a tile beside the target whose area still holds it but spares the caster (re-aimed each tick while held, and dropped if no safe tile is left). An area cast never covers the caster or a player.
- **HH-0752:** The bot host's Release build passes its brain check again: the message parser keeps its own copy of the account name instead of a reference that could dangle, and a spot-ranking check no longer reads a destroyed result. Live bot hosts were not affected.
- **HH-0753:** Casting Staminar Recovery or Great Staminar Recovery near full SP no longer disconnects the caster. The stamina and HP heal spells now cap at the real maximum from the formula file instead of an old hardcoded one, and HP, MP or SP found above the maximum is lowered with a security warning instead of removing the player (only the server sets these values).
- **HH-0748 (step 3):** Mages score area spells over every monster in the square instead of refusing when any other monster stands in reach (d-195). An area spell wins when it beats the best single-target spell by `magic.area_min_gain` (1.3) or holds `magic.area_min_targets` (3) monsters. Players, monsters another player is fighting, non-prey NPCs (guards, bosses, summons) and a pack whose hits would pass the threat budget still block the cast. Cast lines say "N in area".
- **HH-0748 (step 4):** Mages no longer cast Defense Shield on a 60% roll per target (d-195: "using defense shield senselessly"). They shield only when monsters that can hit are attacking or closing with best hits of at least `magic.shield_threat_share` (0.15) of max HP, the fight should last `magic.shield_min_fight_seconds` (8) or more, and the MP reserve holds; never before a harmless target or a one-cast kill. A shield the server does not confirm is retried at most `magic.shield_retry_max` (2) times per target.
- **HH-0748 (step 5):** Mages pit (d-195): when the target stands in a group of `magic.pit_min_group` (3) prey with no player near, a mage shields if the group can hit, tags a few with cheap spells, runs back to keep `magic.pit_gap_tiles` (4), holds an area spell aimed at the tile covering the most monsters and releases when 3 are in it or the nearest is within `magic.pit_release_tiles` (2), then repeats until the group is dead or a cap ends it (SP, leash, idle, `magic.pit_max_seconds` 120). The held aim is re-checked every tick and dropped if a player or non-prey NPC steps into it. Log lines "pit: ...". Risk gating comes in step 6.
- **HH-0748 (step 6):** Pit risk gating (d-197 "Riskier"): a mage pits only at `magic.pit_enter_hp_share` (60%) HP or more with `magic.pit_enter_potions` (2) health potions, not poisoned, with MP for `magic.pit_min_area_casts` (4) area casts, spells strong enough for the kind and a group whose hits stay under `magic.pit_max_threat_share` (0.6). It bails at `magic.pit_bail_hp_share` (30%) HP after the expected burst, when out of mana or potions, poisoned, cut off `magic.pit_bail_interrupts` (2) times, surrounded by `magic.pit_bail_adjacent` (3), or hit from outside the pit; a bail logs its reason, holds the members off and breaks away without looting.
- **HH-0748 (step 7):** Mages that the pit rules would admit rank grouped spots at the pit rate (area casts per kill shared over the group), only where a pit square averages under one monster that would veto a pit. Training dummies are never pit prey, and past `travel.dummy_max_level` (10) bots drop dummy spots while any real spot is open (d-197: dummies for low levels only).
- **HH-0748 (step 8):** Pit mistakes by intelligence ("mistake pit" lines): a dull mage may skip a pit, release on fewer stacked monsters, aim at a member's own tile, keep a shorter gap, bail later (never below `magic.pit_bail_floor_share` 20% HP) or shield out of habit; sizes are `magic.pit_slip_*` keys. Measured slip rate per pit: 77% at intelligence 0.2, 30% at 0.6, 2% at 0.9. No slip lifts a safety veto.
- **HH-0748 (step 5b):** Pit kiting walks (no stamina) and runs only when a coming member is more than `magic.pit_run_inside_tiles` (1) tiles inside the gap; a pit ends for stamina only when a run is due. A mage enters a pit only at `magic.pit_enter_sp_share` (50%) SP or more. Live pits had mostly ended out of stamina for a walk back.
- **HH-0755:** Unkillable report candidates now log the fight since the pick: combat mode, by spell, weapon or bare hands, swings, casts (landed, fizzled, cut off, unanswered), hits and damage, dry give-ups, steps back, no-attack exits and refused motions. Peace mode was ruled out: all 840 reports of the day had attack mode on, 834 of them spell fights. Logging only.
- **HH-0756:** Max stamina now doubles strength as in 2.20 and 3.82: `max_sp` is `(str + angelic_str) * 2 + level * 2` (was `(str + angelic_str) + level * 2`). A str 59, level 42 character goes from 143 to 202 SP. Server, client (synced formulas) and bot host all read the formula; a server restart picks it up.
- **HH-0754:** Every bot mistake (intelligence slip) size is now a bots.json key (d-167): hunt chaser and dawdle (with `hunt.dawdle_min_ms`/`dawdle_max_ms`), pack back-off and box-in, escape burst and late use, magic melee linger, wander wrong turn, hazard reach and errand restock. Defaults equal the old literals, so behaviour is unchanged.
- **HH-0717:** Staggered batch logins: `population.login_batch_size` (0 = off, `logins_per_minute` as before), `login_batch_minutes` (5) and `login_batch_spacing_seconds` (3). With batches on, N bots log in a few seconds apart, then the host waits for the next batch; the ramp and refills share the schedule.
- **HH-0741:** The 300 ms NPC pass runs as 15 slices, one per 20 ms tick (slot i % 15), so no tick carries the whole pass; each NPC still gets its turn every 300 ms. Socket polling moved out of the pass (the main loop polls each tick). The Perf line gains `socket_poll ms` and `npcs N live, V visits/s`; `npc_process ms` is now per slice.
- **HH-0758:** Bot host backoff is tunable (d-167): `population.failure_cooldown_ms`, `max_cooldown_steps`, `task_retry_ms`, `task_retry_max_ms` and `max_task_failures`, defaults unchanged. Enter-game refusals name the reason; a locked character (server_error) and too_many_attempts log as warnings that retry after backoff.
- **HH-0757 (phase 0):** Exploit-finder safety and harness. Server key `bots.allow_probes` (off by default) is sent in the bot handshake (challenge 22 -> 23 bytes, covered by the hello MAC); the bot host sends no probe to a server that did not allow it, and old/new mixes fail the handshake closed. bots.json `exploit` section (off by default; 16 Aresden, 16 Elvine, 8 Traveler, always online, rate and kick limits) with deterministic finder selection, and a probe harness filing `exploit:<class>` reports. No live probes yet.
- **HH-0761 (HH-0757 phase 1, safety):** Exploit-finder harness safety. Probes get a read-only view of the bot and send only through the gate; the silence clock restarts per send with a hard cap (`exploit.probe_max_ms`); proofs about items or gold wait for a relog (`relog_confirm`, `relog_timeout_seconds`); a probe mutes only the specific detector topics its own requests can trip, for that bot, so other faults still report; per-run JSON-lines journal with a size cap and pruning (`journal_max_mb`, `journal_keep`) and a summary CSV. No live probes; the layer stays off by default.
- **HH-0759:** Bots no longer pick hunting spots they cannot walk to. dglv2 is several walkable regions joined only by teleports on dglv2 itself, which the route planner does not take; spot ranking now judges each spot from the bot's arrival tile (its own position on the map, else the landing of the last door in) with the same test as arrival, and a William teleport that lands out of reach of the spot is dropped for the door route. Same-map doors are HH-0762.
- **HH-0760:** A hunting bot no longer drops and re-picks the same monster every update when it has no tile to cast from outside a no-attack area. That drop is its own give-up kind (`no_cast_tile`), held for the whole ignore window even while the monster hits the bot; escape still reacts to the damage.
- **HH-0755:** Unkillable reports are filed only for a real unkillable: the damage since the pick reached the monster's most HP plus the most it can heal in that time (`hunt.unkillable_damage_share`, 1.0; 0 = every give-up), or landed attacks did no damage (`hunt.unkillable_zero_damage_attacks`, 5). The give-up is unchanged; other overruns log a debug line. Measured: 0 of 33 recent reports met the bound (bad fights, HH-0763).
- **HH-0763:** Bots stop hopeless fights. With the step-backs spent and casts cut off in a row (`magic.cut_off_interrupts`, 2) a caster switches to its weapon when that out-damages the monster's regen (`magic.cut_off_weapon_seconds`, 20) or leaves (`give_up::outpaced`, held hard); a fight that deals less than `hunt.min_damage_over_regen` (1.5) x the monster's regen after `hunt.regen_check_seconds` (10) is left, unless the monster is hitting the bot; prey the bot would out-damage too slowly is not picked. Server spell kill at 0 HP is HH-0765.
- **HH-0764:** Bots wear attributed gear. An armour piece or weapon is worth its base x (1 + attribute bonus), each prefix and secondary weighted by an `errands.loot.*_weight` key (exp bonus 0.03 per point x the server multiplier); worn items are scored the same way, so a candidate must beat the worn piece by the existing margin. Casters ignore melee attributes and only casters count mana converting. Attributed upgrades are kept and worn; other attributed items are banked as before.
- **HH-0762:** Bots use doors that teleport within a map. A region graph per map (cached on the map grid) lists doors from one walkable region to another; the route walker takes them toward a goal's region, and on a pass-through map to reach the next door (dglv3 through dglv2); the navigator counts a same-map door as taken only when the bot moved and landed in the expected region. dglv2 spots reachable: aresden 54 -> 100 of 100, elvine 14 -> 100. A failed door route books the spot as unreachable.
- **HH-0766:** A mage's kill estimate uses the spell the fight will cast: when the fight's area-spell veto would refuse the area spell (a crowded square, or the target inside its reach), the pick prices the best single-target spell. The veto is shared with the fight (`area_castable_at`).
- **HH-0706 (HH-0699 P2):** Bots feed the shared faction pool: spot visits (time, exp, kills, bad end), flights from fled visits and route flees, deaths with spot charges, box-ins, hazards on first sight, door and William legs, and live spot occupancy (released whenever a task ends or is replaced, at death and logout). A per-bot reporter feeds the pool of its side or home town; map names are lowercased.
- **HH-0707 (HH-0699 P3):** Bots choose hunting spots from shared faction knowledge: pooled exp/h (others' visits, at least 5 min in all) becomes the prior under the bot's own record, plus a mild shared danger factor and a crowd penalty; curiosity and caution set how far a bot trusts the pool. Near-ties (within 3%) take the cheaper route, then the less crowded spot, never a question. One slip draw per choice can give four shared mistakes (none at intelligence 1.0). New keys `travel.spot_tie_share`, `shared.min_shared_seconds`, `shared.shared_flight_weight`, `shared.wrong_band_max_shift`.
- **HH-0708 (HH-0699 P4):** Route costs learn from the faction's shared leg times: a door or William leg's cost blends pooled leg seconds (deaths count as slow samples and as a death rate) with its static cost, never below it; the monster-map surcharge is added whole, and fresh hazard sightings add `hazard_map_cost` to maps passed through. Used by spot ranking, the route walker and the William choice; with no samples routes are unchanged. A 'shared: route' thought names the cause when learned costs change a route.
- **HH-0710 (d-167):** 43 bot constants left in code are now bots.json keys with unchanged defaults: route costs (`travel.door_cost`, `travel.monster_map_cost`, `travel.max_route_failures`, `travel.route_retry_ms`), death memory (`travel.death_memory_seconds` and its reach, share, weight and danger keys), and the `escape.*` HP, mana, stamina and hunger lines, reaction and pause timings, refusal back-off and escape cooldowns. Tuned HP lines are capped at full HP.
- **HH-0711:** Bots carry recall scrolls by the danger of their hunt (casters and ranged monsters, the spot's danger share, own and shared deaths and hazards), their level and caution, not by caution alone; purchases are capped at `errands.recall_gold_share` of the bot's gold, held scrolls are kept up to the uncapped target, and chat and trade use the same targets, so a bot never offers scrolls it bought for danger. Low intelligence may still forget the restock. New `errands.recall_*` keys.
- **HH-0694:** A bot standing to log out answers ranged hits as well as adjacent ones: any NPC that hit it within `escape.attacker_memory_ms` puts off the logout and hands over to the defence path. The hurt mark now stays pending for that window, so a hit is not lost when the HP drop and the attack arrive in different ticks.
- **HH-0763 (item B, diagnostic):** Mage bots trace every attack cast: at release the target, aim, mana and hit chance are noted, and within `magic.trace_window_ms` the outcome is classified (landed, shared, fizzled, already dead, aim past range, refused, absorbed, target moved, mana spent with no damage). Each no-effect cast gets one feed line and each bot a summary every `magic.trace_summary_casts` casts. Trace only: no fight or cast decision reads it.
- **HH-0678 (d-175):** Bots read the `/online` list (OnlineList and its deltas, plain and detail pages) and the protocol 21 chat relay's GM-tag flag. They look at `/online` sometimes before a party check (by sociability), before a buy or sell shout (by chattiness) and rarely at random; a fresh list makes them pass over GM-tagged players and hold a shout when hardly anyone is on. One request at a time, never sooner than the server's refresh, a per-hour cap and a back-off when no list comes; wire values are clamped. New `online.*` keys.
- **HH-0740, HH-0736:** Bots at 200 stop racing each other to one monster: they pass over a monster a nearer player is within `hunt.contest_tiles` of (default 2 -> 6, range 0..12). The walk out of a closing ring is no longer cut short by the bot's own next pick: while it runs the scan picks nothing (`pack.ring_walk_hold_ms`, 8000), a walk-out with no step in `pack.ring_walk_stall_ms` (1000) or at the retreat line releases it and the bot fights where it stands; walked flights count toward leaving the spot; the fight and the step-back share one stop rule.
- **HH-0761 (P1a, bot server only):** Finder bots get six live exploit probes: odd item amounts on drop and sell (0, -1, -2, INT32_MIN, count+1, INT32_MAX), odd purchase quantities, buying an item the shop keeper does not stock, selling away from a shop, and a charged teleport away from the teleporter. Each probe reads the bag, gold and place back after `exploit.settle_ms` (1000) and calls it proven only when gold or items rise with nothing else in the window (a pickup, a sale, a walk or a hit makes the window not judged); proofs are confirmed after a relog. Probes start only while the bot is idle, not walking and not waiting on an errand's reply, and end inconclusive when an escape, a player fight or a hostile zone takes over. New keys `exploit.purchase_item_id`, `unstocked_item_id`, `shop_keeper_config`. They run only with `exploit.enabled`, the finder role and the server's `bots.allow_probes`.
- **HH-0712, HH-0738:** Fewer bots die mid-escape at 200: a flight leg first looks for a tile, and a straight line to it, clear of the other monsters in view by their search range (at most `escape.leg_shun_max_tiles`, 7; bosses included), never shorter than the normal flight distance, and falls back to the old search when none is clear. A bot with no flight leg at all that is being hit is cornered: it fights back at what hits it even past the too-risky and danger-zone refusals, these answers do not count toward the answer cap, and none starts after the escape's 3-minute limit; a flight leg found later ends it. Standing inside a danger zone, flight legs may end in one.
- **HH-0767:** Bots no longer give way to idle players: only a player who stepped, swung or cast within `hunt.contest_active_ms` (10000; 0 counts every player as before) contests a monster, so an AFK or shopping player beside a spawn no longer makes bots pass it over. A player hitting the bot is still answered.
- **HH-0472 (A18, found live by the HH-0761 probes):** The teleport list and the charged teleport now need a live City Hall Officer (William) on the player's map; before, any map of the same town would do, so a player on the town street could buy a teleport. The charged teleport is also refused for 10 s after taking damage, like the recall scroll (one shared `teleport_handler::damage_lock_ms`). Refusals log a capped security line. The Heldenian teleport list and the city services of L5 are left for a follow-up.
- **HH-0761 (follow-up):** The `items.amount_sell` probe now starts on a single-unit item in a shop; it needed a stack of two and never ran in the first live hour.
- **HH-0768:** Bots pick up free gold they see, not only their own kills' drops: within `errands.loot.free_gold_detour_tiles` (8; 0 turns it off), when no active player is within `free_gold_player_radius` (5) or it has lain `free_gold_grace_seconds` (60), never in a fight; a pile they fail to reach waits `free_gold_retry_seconds` (600). Loot walks now steer around danger zones and hazards.
- **HH-0769:** A bot out of supplies goes back after `errands.supplies_spacing_minutes` (2) instead of the 15-minute errand spacing, for up to `supplies_short_limit` (1) errands in a row; the shop's supply reserve now also holds at the warehouse, smith, tower and spell check.
- **HH-0770 (d-202):** Bots value Sharp and Ancient at their real flat damage and the Special prefix for casters; attributed gear is worn while it beats theirs, else kept from `errands.loot.keep_rare_min_price` (500; armour `keep_rare_armour_min_price` 1000) and sold below it. They read their bank back (up to `errands.max_withdraw_items`, 3) to wear upgrades and sell low rares, repair or drop broken gear, sell rares when the bank is full, and log attributes on equip, bank and withdraw lines.
- **HH-0772:** Higher-level bots venture out: the stay-put spot bonuses fade with level to `travel.stay_bonus_floor_share` (0.2) at `travel.stay_bonus_fade_level` (40), and pooled bad ends count by the evidence behind them (`shared.bad_end_confidence_seconds`, 7200; deaths still count in full). Each plan can log its closed-spot reasons and top alternatives (`travel.log_plan_ranking`).
- **HH-0775:** A spectating GM no longer gets the "This is a battle area" warning each time the watched player enters a fight zone; one already open closes when spectate starts.
- **HH-0771:** Bots with a weapon skill at 100 use critical strikes on hard or dangerous monsters (over `hunt.critical_kill_seconds` 20 s or `critical_hp` 500 to kill, risk over `critical_risk` 0.3, a boss, or an emergency under `critical_emergency_hp_share` 0.4), keep `critical_reserve` (1) and never spend one on prey dying within `critical_easy_swings` (3); `hunt.critical_strikes` turns it off.
- **HH-0774:** A bot's walk to loot lying in a terrain pocket it cannot reach is logged at debug level instead of a walk-failure warning; other failed walks still warn.
- **HH-0777:** Exploit finders gain the tamper probes (bad stat points past the pool and cap, majestic tampering, out-of-range item slots, bad dye targets, bad object ids, unknown request sub-types); each journals the server check it reached, or files a report with proof.
- **HH-0780:** Exploit finders gain the race and duplication probes: item give, drop and pick-up races, trade abuse, bank retrieves outside the warehouse, out-of-range slots and overweight, logout mid-give or mid-sale, and a second login entry; the proof is that two finders' gold and items never rise.
- **HH-0773:** Bots on the way to a hunting spot no longer stop to fight next to a monster they would refuse (`hunt.detour_shun_tiles`, casters judged by their spells), and a bot driven back on the way marks every spot of that map as a bad visit (`travel.route_flee_books_map`).
- **HH-0781:** Exploit finders gain the faction and traveller probes: enemy-town shop, bank and city hall use, a recall scroll inside the damage lock, the traveller level cap and protection spells, and a knockback step with none pending.
- **HH-0773:** Bots walk around danger areas (spawn areas of monsters they would refuse, places a monster type killed them, recent sightings) when a bounded detour exists, and a monster type that killed a bot twice recently ranks its maps as dangerous for that bot (`travel.route_shun*`, `travel.map_killer_min_danger`; the spell-caster map rule is built but off).
- **HH-0773:** A walk whose detour is walled in by recent sightings retries without them, then without death spots, and still goes round the fixed spawn areas before walking plain (`travel.route_shun_drop_tiers`); the level that worked is remembered per route.
- **HH-0773:** An escaping bot that cannot recall (damage lock or no scroll) runs through a nearby door instead (door teleports ignore the lock): never deeper, never the enemy town or a map too dangerous for it, never back through a door it fled through; it gives up on a blocked door and recalls as soon as it can (`escape.door_flight_*`).
- **HH-0773:** Bots under level 40 treat helhounds as out-hitting them when ranking maps, which closes 2ndmiddle to them and nothing else (`travel.map_refused_kinds`, `travel.map_refused_below_level`; unknown kind names warn at startup).
- **HH-0773:** The bot helhound gate now covers levels under 60 (was 40): levels 40-59 also skip 2ndmiddle and the helhound-heavy routes to dglv2 and dglv3, where they measured no better than their next-best spots.
- **HH-0788:** Bots keep a threat memory: every monster seen, with its heading and whether it is lethal to them, kept through escapes and map changes. Routes, prey choice and flight legs read it (new `risk` keys; replaces the hunt's own sightings list).
- **HH-0785:** A citizen standing in the enemy town is force-recalled again, as in 2.20 (d-204); before, the recall timer never ran out for a visitor, so they could stay forever.
- **HH-0773:** The bot helhound gate now closes a map outright when at least 3% of its monsters are helhounds (`travel.map_refused_min_share`), whatever the bot's caution; before, most bots under level 60 still chose 2ndmiddle. An escaping bot whose doors all lead to closed maps still takes one.
- **HH-0791:** Bots leave a hunt early, by recall or the nearest door, as soon as a lethal monster they have just seen is about to reach them, while the recall lock is still down; they then keep off that map for a cool-off (new `risk` keys).
- **HH-0793 (d-206):** Items on the ground now vanish 5 minutes after they land (server setting `timing.ground_item_lifetime_ms`); picking one up and dropping it again restarts its timer.
- **HH-0792 (6a-6c):** Bots keep an aging belief about each place (monsters and players there, with fading confidence over their rough knowledge), notice when what they find differs from what they expected, and choose again when a crowd surprises them; the old crowd memory is folded in (new `explore` keys).
- **HH-0794 (d-209):** Bots focus on levelling: below level 80 they never start PvP, and from 80 to 180 their readiness to start a fight ramps up (`pvp.start_min_level`, `pvp.start_full_level`); fighting back and running are unchanged.
- **HH-0469 (d-100):** Closed an exploit where a spell could be released about a second early: spell releases now get their own 200 ms lag allowance (`timing.spell_release_allowance_ms`) instead of the shared 1000 ms.
