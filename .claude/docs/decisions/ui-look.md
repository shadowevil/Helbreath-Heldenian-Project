# UI look decisions

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-034 Text uses the classic drop shadow (black copy +1 px right and down), rarely an outline. Before styling recreated text.
- d-035 An HD counterpart replaces the lower-quality version: draw HD at every scale, archive the old art. Before keeping a low-res asset with an HD version.
- d-036 No fallbacks to old versions; fallbacks only at the user's discretion. Before keeping an old path beside its replacement.
- d-037 Every dialog inset uses the standard kit inset; only a nested inset may get another shade, asked first. Before drawing a recessed dialog panel.
- d-039 No bitmap fonts: every font is a TTF; AvQest cleared to ship. Before drawing text from a sprite sheet.
- d-046 Unified dialog text styles: light text with the black drop shadow, red headings kept, inset unchanged. Before colouring or styling dialog text.
- d-047 VSync on by default; the frame cap is the fallback. Before changing display defaults.
- d-048 Black Chancery (Bitmap1) text keeps its 3.82 colouring, an exception to d-046. Before styling Bitmap1 text.
- d-050 UI text: regular Tahoma with the kit's 0.5 px faux bold, rasterised at output size; no nearest-neighbour UI or screen scaling. Before changing fonts, text rendering or scaling.
- d-064 Login panel fades in 100 ms after the screen switch (was 500 ms). Before changing fade timing.
- d-082 Dialog content is clipped to its content area by scissor rects, or held inside it by hard constraints. Before drawing dialog content.
- d-105 Panel kit art: nearest when scaled down, smooth when scaled up. Before changing kit sampling.

## d-034 Text uses the classic drop shadow, rarely an outline

- Date: 2026-11-25.
- Quotes: "the font you have shows an outline instead of a drop shadow like the original which usually is just a copy of the drawn text colored black and moved 1px to the left and down 1px" / "sorry 1px to the right*"; "Typically in this game we won't use outlines very much".
- Decided: recreated text uses the game's classic drop shadow: a black copy of the text drawn 1 original pixel right and 1 down, beneath it, scaled with the art (2 art px at 1.8x). Outlines around text are the exception, not the default.
- Recorded in: HH-0089 (login recreation).

## d-035 An HD counterpart replaces the lower-quality version

- Date: 2026-11-25.
- Quotes: "We should also be replacing lower quality versions if we have a hd counterpart"; "Archiving the old versions".
- Decided: where an HD version of an art asset exists, the game draws the HD version at every scale, and the lower-quality version is retired. The old version is archived byte-identical under `working/archive/` and never deleted. This narrows the earlier "keep the 4:3 version as well" (HUD sheet): the 4:3 layout stays, but not the low-resolution pixels.
- Recorded in: HH-0100 (HUD HD atlas).

## d-036 No fallbacks to old versions; fallbacks only at the user's discretion

- Date: 2026-11-25.
- Quote: "We should not have fallbacks if we have created new versions - fall backs are only at my discression".
- Decided: once a new version of an asset or code path exists, the old one is removed rather than kept as a fallback. A fallback exists only when the user asks for it. Extends d-035.
- Recorded in: HH-0105 (newmaps fallback removed).

## d-037 Every inset uses the standard kit inset; a nested inset may get its own shade

- Date: 2026-11-25.
- Quote: "We should follow the standard for every inset. If we inset more than once, then we can talk about another shade" (with a capture of the character dialog).
- Decided: every recessed panel (inset) in a recreated dialog is the panel kit's standard inset with its standard background (`stone_field`, the kit default, as in the character dialog). The item-upgrade slot's `leather` (HH-0093) sits inside the dialog's inset, so it is the nested case, and the user approved it before this ruling. Old art's own shade is not matched per dialog. Only an inset drawn inside another inset is a case for a different shade, and that is raised with the user first.
- Recorded in: HH-0093 (item-upgrade slot).

## d-046 Unified dialog text styles: light text with the drop shadow

- Date: 2026-11-26.
- Quote: "Can we also increase the contrast of the dialog text? We need to unify all of the text throughout the dialogs so they are consistent." then, on the preview, "Proposed is approved".
- Decided: every dialog draws text through one shared set of named styles. On stone: labels cream (244,232,200), values and body white, selected yellow (250,250,0), disabled tan (170,156,128), warning salmon (255,120,100), positive light green (140,230,140), all with the black +1 px drop shadow (d-034); headings and titles stay red with their shadow (HH-0124). The standard inset is not darkened ("No keep as is", 2026-11-26).
- Recorded in: HH-0151; preview `build/screenshots/hh0151/text_styles_preview.png`.

## d-047 VSync on by default

- Date: 2026-11-26.
- Quote: "Turn vsync on by default".
- Decided: the client's default display setting has vsync on; the software frame cap remains the fallback when vsync is off or ineffective.
- Recorded in: HH-0141.

## d-048 Black Chancery text keeps the 3.82 colouring

- Date: 2026-11-26.
- Quote: "The spell name text is wrong from the original - can you make it return to the original coloring?" then "That was meant to be specifically for that font face - black chancery should be the exception as usually it is for specific things".
- Decided: d-046's unified styles apply to the default font face. Text in Black Chancery (Bitmap1, the old sprite font 000) is the exception: it keeps its original 3.82 colouring and highlight, the spell names included.
- Recorded in: HH-0161.

## d-050 Bold UI Tahoma, smooth scaling for UI and screen

- Date: 2026-11-27.
- Quotes: "Use bold and raster scaled smooth" (choosing from the HH-0170 render options); "We shouldn't need to be using nearest neighbor scaling anywhere" / "At least UI/screen scale wise".
- Corrected the same day: "The text should not be scaled at all - we should be adjusting font sizes to fit the same space for all resolutions".
- Revised the same day: the bold face was "too bold" across the UI; the user picked the Character Info dialog's look ("This font is acceptable"): the regular face with the panel kit's 0.5 px faux bold.
- Decided: UI text uses the regular Tahoma face (`wine_tahoma.ttf`) with the panel kit's 0.5 px faux bold, the weight the Character Info dialog already had; the bold face is not used for UI text. Text is never scaled as an image: it is rasterised at the window's output resolution with the font size chosen so the text fills the same logical space at every resolution. No UI or screen scaling path uses nearest-neighbour filtering: whatever scales the UI or the whole screen to the window filters smoothly. Measurement method (nearest-neighbour downsampling to compare against 3.82 at native size) is not rendering and is unaffected. Exception: "The top bar can remain the thin tahoma font" - the top status bar (FPS / PING / FRAME) keeps the regular face. "gauge numbers can remain what they are now" - the HP/MP/SP gauge numbers keep the bold face (HH-0128). Baked lettering in art stays as it is ("Leave the art - fix the drawn font text we draw").
- Recorded in: HH-0170.

## d-039 No bitmap fonts; every font is a TrueType font

- Date: 2026-11-26.
- Quote: "Yes AvQest is fine to ship" / "We should not have any bitmap fonts anymore".
- Decided: the client draws no text from sprite-sheet (bitmap) fonts. Bitmap1 (sprite_fonts 000) becomes Black Chancery, Bitmap2 (001) becomes AvQest, and the Numbers font (digits in sprite_fonts 002) moves to a TTF as well. The old sheets are archived (d-035, d-036). AvQest is cleared to ship: its licence (1001Fonts Free For Commercial Use, https://www.1001fonts.com/licenses/ffc.html) bars distributing the font, and the user ruled "Ship the TTF as is" (2026-11-26), so avqest.ttf ships as a loose file.
- Recorded in: HH-0080 (Bitmap1/Bitmap2), HH-0085 (the numeral sheet).

## d-064 The login panel appears 100 ms after the screen switch

- Date: 2026-11-27.
- Quote: "I would say move it to 100ms" (asked how the login panel should appear: it waited 500 ms, then faded over 200 ms).
- Decided: the login panel's fade-in starts 100 ms after the screen switch (was 500 ms); the 200 ms fade stays.
- Recorded in: HH-0242 (screen_login.cpp fade_delay_ms).

## d-082 Dialog content is clipped to its content area

- Date: 2026-11-29.
- Quote: "We have to make sure we are using scissor rects to ensure clipping outside the content area doesn't happen or the dialog for content that should remain - or very hard constraints" (with a screenshot of the crusade job dialog, its text spilling over the inset edge).
- Decided: dialog content never draws outside its content area: it is drawn under a scissor rect for that area, or kept inside it by hard layout constraints.
- Enforced by: project hook K1 (`.claude/hooks/clip_guard.py`, log-only), which flags a client edit that sets a clip area without restoring it.
- Recorded in: HH-0323.

## d-105 Panel kit art scales down by nearest, up by smooth

- Date: 2026-11-30.
- Quote: "So if we scale down from the art we should use nearest neighbor with half px over. If we scale up then we would use bilinear scaling/smooth scaling" (after the HH-0497 renders of the panel kit pieces).
- Decided: a panel kit piece drawn smaller than its art is sampled nearest, at the alignment of the render's "half px over" row (the upper-left pixel of each group); drawn larger than its art, it is filtered smooth. An exception to d-050 for the panel kit; the HD art itself is still the only art (d-035).
- Recorded in: HH-0497.
