# panel_kit

Builds the runtime dialog and button kit the client composes panels from (HH-0054, client task HH-0059).

- `build_panel_kit.py` slices the art sheets and writes `staged/client/sprites/panelkit/panel_kit.png` and `panel_kit.json`.
  The PNG is the atlas; the JSON holds the frames and the recipes.
- `magic_circle.py` generates the `magic_circle` frame (200x200 RGBA hexagram-in-ring bevel for the magic dialog, HH-0071;
  needs numpy and scipy). The json frame carries a `placement` (dialog `magic`, top-left 28,62 in the 258x328 dialog).
- `compose.py` is the reference composer: what the client's `panel_kit` class must draw. It reads only the staged kit.
- `text_fx.py` draws the multi-pass button text used by `compose.py`.
- `build_hud_kit.py` slices the 2.4x HD HUD action-bar sheet (`working/classic_ui/hd/gamedialog_sprite_6.png`) into
  `staged/client/sprites/hudkit/hud_kit.png` and `hud_kit.json` (HD atlas rects with each part's game-pixel size,
  bar-relative layout, gauge offsets), for the client's `hud_kit` class (HH-0068, HD since HH-0100). The client draws
  the HD frames at every scale; the old native kit is archived in `working/archive/hudkit/`. Same `--check` /
  `--dry-run` and exit codes as `build_panel_kit.py`.

The client specs are `.claude/design/plans/panel-kit-runtime.md` and `.claude/design/plans/hud-kit-runtime.md`.

## Inputs

The art sheets live in `working/classic_ui/hd/`. That folder is gitignored and exists only on the author's machine:

- `panel_building.png`: corners, bevels, rings, flourishes, wood bars, backgrounds and small buttons.
- `button_panel.png`: the button frame, faces and caps.

## Frame sizes

Every frame in the JSON has a `size`, the game pixels it draws at; `w` and `h` are its atlas pixels. They differ only for
the HD small buttons (`HD_CELLS` in the tool), which draw at exactly half their 2x art, never stretched: 29x29 art in a
30x30 cell at 15x15, 23x24 and 24x24 in 24x24 at 12x12, the 51x51 ring in 52x52 at 26x26, the 13x15 skill arrows in 16x16
at 8x8. The padding is transparent. At a UI scale where such a piece is drawn no larger than its
art (up to 2x) the client bakes it nearest: whole pixels, each from source pixel floor(pixel * art size / drawn size), so
the upper-left of its group (d-105). Drawn larger it is filtered smooth, as the 1x pieces are at every scale. `compose.py`
draws the same 1x bake. HD frames sit on a 4 px grid with 4 px of extruded edge, so smooth draws never blend the gap in.

Both tools refuse to write under `working/`. Change art there, then rebuild. Never hand-edit the staged kit.

## Commands

```
python tools/panel_kit/build_panel_kit.py            # rebuild staged/client/sprites/panelkit/
python tools/panel_kit/build_panel_kit.py --check    # rebuild in memory, compare with the staged kit; writes nothing
python tools/panel_kit/build_panel_kit.py --dry-run  # list pieces and files; writes nothing
python tools/panel_kit/compose.py                    # preview to build/panel_kit_preview/preview.png
```

**`--check` exit codes:**
- 0: identical bytes.
- 1: the kit differs. If only the PNG encoding changed but the decoded pixels and the JSON match, it says so.
- 2: missing or unreadable art sheets, or a build error.

**Outputs:**
- Deterministic: the same sheets always give the same bytes.
- Each file is written to `.tmp` and then renamed, PNG first and JSON last, so a failed build cannot leave a mismatched pair.

## Needs

Python 3 with Pillow (both tools), numpy (`compose.py`, `text_fx.py`, `magic_circle.py`) and scipy (`magic_circle.py`). Console output is ASCII.
