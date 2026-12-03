# Decisions: UI scaling

*Split from ui-look.md 2026-11-30 (d-026 size limit). Read before changing how UI art or text is scaled or sampled.*

## Contents

- d-050 UI text: regular Tahoma with the kit's 0.5 px faux bold, rasterised at output size; no nearest-neighbour UI or screen scaling. Before changing fonts, text rendering or scaling.
- d-105 Panel kit and action bar art: nearest at every scale, UI AA on the seams. Before changing UI sampling.
- d-107 Two text weights: the fake bold is semi-bold, bold is real bold. Before changing a text weight.
- d-108 Regular Tahoma everywhere except the gauges (replaced by d-109 the same day).
- d-109 Text weights in use: regular, semi-bold labels, bold category titles. Before changing a text weight.
- d-110 Two button sizes, large and regular. Before adding or resizing a button.
- d-115 Dialog titles and yellow headers: one recipe, header text regular. Before changing title, header or category text.
- d-116 Small button labels: Tahoma regular 11, own spacing, smooth. Before changing a button label.

## d-050 Bold UI Tahoma, smooth scaling for UI and screen

- Date: 2026-11-27.
- Quotes: "Use bold and raster scaled smooth" (choosing from the HH-0170 render options); "We shouldn't need to be using nearest neighbor scaling anywhere" / "At least UI/screen scale wise".
- Corrected the same day: "The text should not be scaled at all - we should be adjusting font sizes to fit the same space for all resolutions".
- Revised the same day: the bold face was "too bold" across the UI; the user picked the Character Info dialog's look ("This font is acceptable"): the regular face with the panel kit's 0.5 px faux bold.
- Decided: UI text uses the regular Tahoma face (`wine_tahoma.ttf`) with the panel kit's 0.5 px faux bold, the weight the Character Info dialog already had; the bold face is not used for UI text. Text is never scaled as an image: it is rasterised at the window's output resolution with the font size chosen so the text fills the same logical space at every resolution. No UI or screen scaling path uses nearest-neighbour filtering: whatever scales the UI or the whole screen to the window filters smoothly. Measurement method (nearest-neighbour downsampling to compare against 3.82 at native size) is not rendering and is unaffected. Exception: "The top bar can remain the thin tahoma font" - the top status bar (FPS / PING / FRAME) keeps the regular face. "gauge numbers can remain what they are now" - the HP/MP/SP gauge numbers keep the bold face (HH-0128). Baked lettering in art stays as it is ("Leave the art - fix the drawn font text we draw").
- Recorded in: HH-0170.

## d-105 Panel kit and action bar art is sampled nearest

- Date: 2026-11-30.
- Quote: "So if we scale down from the art we should use nearest neighbor with half px over. If we scale up then we would use bilinear scaling/smooth scaling" (after the HH-0497 renders of the panel kit pieces).
- Decided: a panel kit piece drawn smaller than its art is sampled nearest, at the alignment of the render's "half px over" row (the upper-left pixel of each group); drawn larger than its art, it is filtered smooth. An exception to d-050 for the panel kit; the HD art itself is still the only art (d-035).
- Amended the same day, on the comparison page: "It appears that nearest half px over is the best call - and using AA on the UI will improve - so lets go with that and the new kit"; scope, asked: "Kit and action bar"; UI anti-aliasing, asked: "0% = pure nearest".
- Decided now: panel kit and action bar art is nearest at every scale, up and down; painted menu screens stay smooth. UI Anti-Aliasing softens only the seams of enlarged kit and action bar art, from pure nearest at 0% to a one-pixel blend at 100%; art drawn smaller stays pure nearest.
- Recorded in: HH-0497, HH-0500.

## d-107 Fake bold is semi-bold, bold is real bold

- Date: 2026-11-30.
- Quote: "We want fake bold to be semi-bold while bold being real bold" (after the 1.8x look: "how come we aren't using the semi-fake bold as before? Seems all UI text is now using tahoma bold").
- Decided: the fake bold reads as a semi-bold; text that is bold uses a real bold face. Amends d-050. Confirmed by the user ("Correct"): the HP/MP/SP numbers stay real bold and the top bar stays thin. Weight: "If bold is 2x the original then semi-bold should be 1.5x original". "Essentially the middle of both comparison wise": the midpoint between the regular and the bold stroke. On the overlay mockup: "We can go with your recommended - but I would also say that the character spacing also needs to adjust when using the semi-bold otherwise letters bleed together slightly": the fake bold's copy is moved by the midpoint snapped to a whole screen pixel (1 px at 1.8x), and the letter spacing grows with it. "Semi-bold with +1 pixel is perfect." (1.8x: copy and spacing one screen pixel each).
- Recorded in: HH-0521.

## d-108 Regular Tahoma everywhere except the gauges

- Date: 2026-11-30.
- Quote: "But also, do me a favor lets move back to using just regular tahoma all over except the gauges".
- Decided: Tahoma text is drawn in the regular face without a fake bold; the HP/MP/SP gauge numbers keep real bold. Supersedes d-050's fake bold; d-107 stays as the definition of the weights.
- Recorded in: HH-0521.

## d-109 Regular by default, semi-bold labels, bold category titles

- Date: 2026-11-30.
- Quote: "Alright whatever we did regular looks good again - so default is regular, semi-bold for a little more emphasis such as labels and bold for a higher emphasis such as category titiles" (on the trial client with regular Tahoma).
- Decided: UI text is regular; labels are semi-bold (d-107's definition); category titles are real bold. Buttons, the same day: "However the buttons should remain bold". "If bold makes some buttons bleed - then we can drop it down to semi-bold - but bold if it fits, semi-bold as a fallback". "If semi-bold doesn't work. revert back to bold and decrease font size, then rinse repeat". Field labels that do not fit: "Use semi-bold, expand the right side as needed to fit them." The HP/MP/SP numbers stay real bold and the top bar stays thin. Replaces d-108 and d-050's fake bold default.
- Recorded in: HH-0521.
- Added 2026-11-30: "If the dialog hits more than 50% of the original width, we need to evaluate". Then: "Sorry 150%", "i.e. 1.5x the original". A dialog may widen to at most 1.5x its original width; past that it goes to the user.

## d-110 Two button sizes

- Date: 2026-11-30.
- Quote: "We want to try and live with the 2 button sizes we have. Large and regular".
- Decided: buttons use the two existing sizes; a label that does not fit follows d-109's fallback, the button is not resized. Exception: the Select Character buttons keep the size they have on their painted screen (373x50 at 1920x1080), labels in real bold serif: "The size today is perfect using Bold". On the 133x36 (74x20 at 1.8x) Create and Cancel of the same mockup, bold: "This is the regular". On the 373x50 Select Character buttons, real bold serif: "This is the large" (207x28 UI units; not the kit's unused 176x24). Scaling: "So if we scale it down to 800x600 - whatever that size is the same - then scaling up to whatever resolution ratio wise - it should be proportionate". "800x600 is the base 1x. But we use higher resolution assets, so when we have higher resolutions, we don't compromise on the fidelity". Fonts: "we don't want to "scale" our fonts - we want to change the rendered font size to match properly". "Scaling the rendered font makes the quality go down".
- Recorded in: HH-0522.

## d-115 Dialog titles and yellow headers share one recipe

- Date: 2026-11-30.
- Quotes: "I would say they are exactly the same post processing"; "The only difference is the main font coloring"; "If B is simplier and easier to draw then use that"; "If we use the settings I have now It looks right"; "Once we fix the yellow headers we should move that same style and coloring into the system menu for the category headers"; "Tahoma is fine - and using regular is also perfect."
- Decided: the glyph run with a shadow #211818 at 75% moved exactly 1 screen px right and down, and a white additive rim at 30% moved 1 screen px left and up, at every scale; coverage raised to 1/2.2 (Photoshop's "Strong"). Titles: Liberation Serif 16 px, tracking 0.05 em, their red. Yellow headers and the System Menu's categories: Tahoma regular, each at its present font size, #EFD6A5 (replaces d-109's bold for these). The construction is the user's `working/sprite_work/GameDialog/dialog recreation.psd`.
- Added 2026-11-30, System Menu: "Maybe we bump the category up to semi-bold and drop the labels here to regular?" Its categories are semi-bold, its row labels regular.
- Recorded in: HH-0521.

## d-116 Small button labels are regular 11, smoothed

- Date: 2026-11-30.
- Quotes: "I think the button text for the small buttons can move down to regular, but use smoothing for the button text"; "Regular spacing"; "Do 11, smooth".
- Decided: labels of the 74x20 buttons are Tahoma regular 11 px, tracking 0, antialiased, without Strong (replaces d-109's bold for them). Large buttons are unchanged.
- Recorded in: HH-0521, HH-0522.
