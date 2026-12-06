# UI look decisions

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-034 Text uses the classic drop shadow (black copy +1 px right and down), rarely an outline. Before styling recreated text.
- d-035 An HD counterpart replaces the lower-quality version: draw HD at every scale, archive the old art. Before keeping a low-res asset with an HD version.
- d-036 No fallbacks to old versions; fallbacks only at the user's discretion. Before keeping an old path beside its replacement.
- d-037 Every dialog inset uses the standard kit inset; only a nested inset may get another shade, asked first. Before drawing a recessed dialog panel.
- d-039 No bitmap fonts: every font is a TTF; AvQest cleared to ship. Before drawing text from a sprite sheet.
- d-143 Small TTF faces: native size, antialiased (option C); hinting is a player setting. Before changing how the small faces rasterise.
- d-046 Unified dialog text styles: light text with the black drop shadow, red headings kept, inset unchanged. Before colouring or styling dialog text.
- d-047 VSync on by default; the frame cap is the fallback. Before changing display defaults.
- d-048 Black Chancery (Bitmap1) text keeps its 3.82 colouring, an exception to d-046. Before styling Bitmap1 text.
- d-064 Login panel fades in 100 ms after the screen switch (was 500 ms). Before changing fade timing.
- d-082 Dialog content is clipped to its content area by scissor rects, or held inside it by hard constraints. Before drawing dialog content.
- d-140 Text on art is drawn dynamically, never baked into the image. Before adding or replacing art with text in it.
- d-176 F11 toggles dialog transparency as in 3.82 (screenshot on Print Screen); every in-game dialog frame follows it at one alpha; no new hotkeys. Before changing hotkeys or dialog transparency.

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

## d-140 Text on art is drawn, never baked into the image

- Date: 2026-12-01.
- Quote: "The inventory will need some text-re-rendered on them as we are going to move to dynamic text instead of statically baked text."
- Decided: text on interface art is drawn by the client and no longer baked into the images; it comes from the localization (d-139).
- Recorded in: HH-0608.

## d-143 The small TTF faces render at native size, antialiased, with hinting a player setting

- Date: 2026-12-02.
- Quote: "I will say option C looks the cleanest of them all but we should have an option to turn off hinting for users who don't want it but I think that is the best option" (comparing, for the six small faces in game_fonts.h, A: today's 21x render point-sampled to 1:1, B: native size monochrome, C: native size antialiased). Then, asked what the setting turns off: "Hinting only"; asked whether to build a debug toggle first: "Switch straight to C".
- Decided: the six faces render at their native size with antialiasing (option C), replacing the 21x oversample method entirely. A player setting turns FreeType hinting off (smooth edges kept, exact outlines); hinting is on by default. No debug toggle and no second path (d-049).
- Recorded in: HH-0621.

## d-176 F11 transparency, Print Screen screenshot, every dialog translucent

- Date: 2026-12-06.
- Quote: "2.20 and 3.82 should be F11 if I am not mistaken?" and "We want to avoid creating new hotkeys" (on dialog transparency; the 3.82 client toggles m_bDialogTrans on VK_F11, with Ctrl+W as a copy, and takes screenshots on VK_SNAPSHOT). Then "Print Screen, as in 3.82 (Recommended)" (where screenshots go) and "All the same, as in 3.82 (Recommended)" (text-heavy dialogs get the same transparency).
- Decided: F11 toggles dialog transparency again (Ctrl+W stays); screenshots move back to Print Screen, and if the input library cannot see Print Screen on a platform that is reported to the user before anything else is chosen. Every in-game dialog frame follows the setting at one alpha (0.25, as 3.82), read once in the shared frame helpers; text stays opaque; front-end notices (connecting, login messages) stay opaque. No new hotkeys are invented; key changes restore 3.82 behaviour.
- Recorded in: HH-0680.
