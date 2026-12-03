"""K1: scissor-rect hygiene for dialog content (user, 2026-11-29, d-082 in
.claude/docs/decisions/ui-look.md): "We have to make sure we are using scissor rects to ensure
clipping outside the content area doesn't happen or the dialog for content that should remain - or
very hard constraints".

The rule: dialog content never draws outside its content area; it is drawn under a scissor rect for
that area (renderer set_clip_area) or kept inside by hard layout constraints.

Classification: (c) partly checkable. Whether content stays inside the area is geometry (text widths,
translated strings, runtime sizes) and is NOT statically checkable. What a hook can see is how a
scissor is USED in an edit, because two misuses defeat d-082 even when a clip exists:
  no_save     the added code calls set_clip_area but never get_clip_area. The call REPLACES the active
              clip instead of intersecting with it, so a nested clip wider than the dialog's content
              area (or a reset to the full screen) lets content escape the dialog's clip;
  no_restore  the added code saves the clip with get_clip_area but calls set_clip_area fewer than
              twice per save, so the clip is never put back and leaks onto everything drawn after.
The convention in the tree (minimap.cpp, panel_kit.cpp clipped_text) is: get_clip_area, intersect,
set_clip_area, draw, set_clip_area(saved). An RAII helper whose name contains clip_scope,
scoped_clip, clip_guard or clip_restore counts as balanced, and so do the dialog clip framework's own
names in sources/client/dialog_box.h/.cpp (HH-0323): draw_scoped, clip_content, frame_layer,
apply_clip, set_framework_clip. Known miss by design: the names are credited anywhere in a fragment, so
a dialog edit that mentions one of them and also adds a bare set_clip_area is not flagged.

Scope: first-party C++ under sources/client/ and sources/ccontrols/ (the renderer's own definitions
live in sources/dependencies/shared/ and sources/sfml_engine/ and are not covered). Fragment based:
only the added text is seen (a Write's baseline is the result's originalFile), so an edit that adds
one half of a save/restore pair and leaves the other half in unchanged lines can false-positive;
old_string context that contains get_clip_area is credited. Early returns between the set and its
restore are not seen. Not checkable: literal x bounds outside an inset, text wider than its box.
A runtime Debug assertion or a build-time tree scan with the same classify() fits better (see
hook-rules/k1-dialog-clip.md).

classify() is pure; the live hook and the replay both call it.
"""
import re

from hooklib.cpp_text import code_only

RULE_ID = "K1"
PREFIXES = ("sources/client/", "sources/ccontrols/")
EXTS = (".cpp", ".cc", ".cxx", ".c", ".h", ".hpp", ".hxx", ".inl", ".ipp")

_SET = re.compile(r"\bset_clip_area\s*\(")
_SET_DEF = re.compile(r"\bvoid\s+(?:[\w:]+::)?set_clip_area\s*\(")
_GET = re.compile(r"\bget_clip_area\s*\(")
_GET_DEF = re.compile(r"\bget_clip_area\s*\(\s*\)\s*const\b")
_RAII = re.compile(r"\b\w*(?:clip_scope|scoped_clip|clip_guard|clip_restore)\w*\b"
                   r"|\b(?:draw_scoped|clip_content|frame_layer|apply_clip|set_framework_clip)\b")

MSG = ("K1: %s uses a scissor rect without keeping the active clip (%s). d-082: dialog content is "
       "clipped to its content area, so a nested clip must read get_clip_area and intersect with it, "
       "then put the saved clip back with set_clip_area (or use the framework's scoped clip helper). "
       "A bare set_clip_area replaces the dialog's clip or leaks onto later drawing.")


def applies(rel):
    """True for a first-party C++ source or header under a covered folder (relative path)."""
    if not rel:
        return False
    r = rel.replace("\\", "/").lower()
    return r.endswith(EXTS) and any(r.startswith(p) for p in PREFIXES)


def counts(text):
    """(sets, gets, raii) in the code of `text`: clip calls only, never prose, strings or definitions."""
    code = code_only(text)
    sets = len(_SET.findall(code)) - len(_SET_DEF.findall(code))
    gets = len(_GET.findall(code)) - len(_GET_DEF.findall(code))
    return max(sets, 0), max(gets, 0), bool(_RAII.search(code))


def classify(rel, pairs):
    """The hit for one write, or None. `pairs` is [(new_text, old_text)]: the text written and the
    text it replaced ('' for a new file or an unknown original). Only a pair that ADDS a
    set_clip_area call is judged."""
    if not applies(rel):
        return None
    kinds = set()
    n_sets = 0
    for new, old in pairs:
        s_new, g_new, raii = counts(new)
        s_old, g_old, _ = counts(old)
        if s_new <= s_old or raii:
            continue
        gets = max(g_new, g_old)
        if gets == 0:
            kinds.add("no_save")
        elif s_new < 2 * gets:
            kinds.add("no_restore")
        else:
            continue
        n_sets += s_new - s_old
    if not kinds:
        return None
    return {"rule": RULE_ID, "path": rel.replace("\\", "/"), "n_added": n_sets, "kinds": sorted(kinds)}


def message(hit):
    return MSG % (hit["path"], ", ".join(hit["kinds"]))


D = "sources/client/dialog_box_crusade_job.cpp"
BALANCED = ("const hb::shared::geometry::GameRectangle prev = renderer.get_clip_area();\n"
            "renderer.set_clip_area(l, t, w, h);\ndraw_text();\n"
            "renderer.set_clip_area(prev.Left(), prev.Top(), prev.Right() - prev.Left(), prev.Bottom() - prev.Top());\n")
# (name, rel, [(new, old)], expected subset of the hit or None)
SELF_TEST = [
    # --- must fire
    ("bare set fires", D, [("renderer.set_clip_area(x, y, w, h);\ndraw_text();\n", "")], {"kinds": ["no_save"]}),
    ("pointer call fires", D, [("m_renderer->set_clip_area(x, y, w, h);\n", "")], {"kinds": ["no_save"]}),
    ("two sets no get fires", D,
     [("renderer.set_clip_area(x, y, w, h);\ndraw();\nrenderer.set_clip_area(0, 0, 800, 600);\n", "")],
     {"kinds": ["no_save"], "n_added": 2}),
    ("saved but not restored fires", D,
     [("auto prev = renderer.get_clip_area();\nrenderer.set_clip_area(x, y, w, h);\ndraw();\n", "")],
     {"kinds": ["no_restore"]}),
    ("two saves one pair fires", D,
     [(BALANCED + "auto p2 = renderer.get_clip_area();\nrenderer.set_clip_area(1, 2, 3, 4);\n", "")],
     {"kinds": ["no_restore"]}),
    ("header inline fires", "sources/client/dialog_box.h", [("void f() { r.set_clip_area(1, 2, 3, 4); }\n", "")],
     {"kinds": ["no_save"]}),
    ("ccontrols folder fires", "sources/ccontrols/list_view.cpp", [("r.set_clip_area(1, 2, 3, 4);\n", "")],
     {"kinds": ["no_save"]}),
    ("backslash path fires", "sources\\client\\panel_kit.cpp", [("r.set_clip_area(1, 2, 3, 4);\n", "")],
     {"path": "sources/client/panel_kit.cpp"}),
    ("multiedit second edit fires", D,
     [("int a = 1;\n", "int a = 0;\n"), ("r.set_clip_area(1, 2, 3, 4);\n", "")], {"kinds": ["no_save"]}),
    ("code after a comment fires", D, [("/* x */ r.set_clip_area(1, 2, 3, 4); // clip\n", "")], {"kinds": ["no_save"]}),
    ("bare set in dialog_box.cpp with no framework name fires", "sources/client/dialog_box.cpp",
     [("void f()\n{\n\tm_game->m_Renderer->set_clip_area(0, 0, 800, 600);\n}\n", "")], {"kinds": ["no_save"]}),
    ("name that only contains a framework name fires", D,
     [("my_apply_clipping(x);\nrenderer.set_clip_area(1, 2, 3, 4);\n", "")], {"kinds": ["no_save"]}),
    # --- must not fire
    ("balanced block silent", D, [(BALANCED, "")], None),
    ("two balanced blocks silent", D, [(BALANCED + BALANCED, "")], None),
    ("raii helper silent", D, [("scoped_clip clip(renderer, x, y, w, h);\nr.set_clip_area(1, 2, 3, 4);\n", "")], None),
    ("clip scope helper silent", D, [("hb::client::clip_scope guard(r, rect);\n", "")], None),
    ("restore half with get in old text silent", D,
     [("draw();\nrenderer.set_clip_area(prev.Left(), prev.Top(), w, h);\n",
       "auto prev = renderer.get_clip_area();\nrenderer.set_clip_area(l, t, w, h);\ndraw();\n")], None),
    ("extra sub-clip under one save silent (known miss by design)", D,
     [(BALANCED + "renderer.set_clip_area(1, 2, 3, 4);\n", BALANCED)], None),
    ("unchanged clip count silent", D, [(BALANCED.replace("draw_text", "draw_more"), BALANCED)], None),
    ("bare set already in old text silent", D,
     [("r.set_clip_area(1, 2, 3, 4);\nint y = 2;\n", "r.set_clip_area(1, 2, 3, 4);\nint y = 1;\n")], None),
    ("removing a clip silent", D, [("draw();\n", "r.set_clip_area(1, 2, 3, 4);\ndraw();\n")], None),
    ("get only silent", D, [("const auto c = renderer.get_clip_area();\n", "")], None),
    ("comment mention silent", D, [("// call set_clip_area(x, y, w, h) before drawing\n/* set_clip_area( */\n", "")], None),
    ("string mention silent", D, [('log("set_clip_area(1, 2)");\n', "")], None),
    ("definition silent", "sources/client/gfx.cpp", [("void Gfx::set_clip_area(int x, int y, int w, int h)\n{\n}\n", "")], None),
    ("declaration silent", "sources/client/gfx.h", [("virtual void set_clip_area(int x, int y, int w, int h) = 0;\n"
                                                      "GameRectangle get_clip_area() const = 0;\n", "")], None),
    ("framework apply_clip body silent (the HH-0323 false positive)", "sources/client/dialog_box.cpp",
     [("void apply_clip(IRenderer& renderer, const GameRectangle& clip)\n{\n"
       "\trenderer.set_clip_area(clip.x, clip.y, clip.width, clip.height);\n}\n", "")], None),
    ("framework draw_scoped body silent", "sources/client/dialog_box.cpp",
     [("void IDialogBox::draw_scoped()\n{\n\tm_frame_clip = renderer.get_clip_area();\n"
       "\trenderer.set_clip_area(m_frame_clip.x, m_frame_clip.y, 1, 1);\n}\n", "")], None),
    ("framework clip_content silent", "sources/client/dialog_box.cpp",
     [("clip_content(x, y, kit_layout::notice_panel);\nr.set_clip_area(1, 2, 3, 4);\n", "")], None),
    ("framework frame_layer silent", "sources/client/dialog_box.cpp",
     [("const frame_layer frame(*this);\nr.set_clip_area(1, 2, 3, 4);\n", "")], None),
    ("framework set_framework_clip silent", "sources/client/dialog_box.cpp",
     [("set_framework_clip(rect);\nr.set_clip_area(1, 2, 3, 4);\n", "")], None),
    ("framework name mentioned beside a bare set is a known miss", D,
     [("clip_content(x, y, area);\nrenderer.set_clip_area(0, 0, 800, 600);\n", "")], None),
    ("clip variable name silent", D, [("int clip_area_w = 4;\nset_clip_area_default();\n", "")], None),
    ("empty text silent", D, [("", "")], None),
    ("no pairs silent", D, [], None),
    ("renderer definitions not covered", "sources/sfml_engine/sfml_renderer.cpp", [("r.set_clip_area(1, 2, 3, 4);\n", "")], None),
    ("shared render not covered", "sources/dependencies/shared/render/renderer.h", [("r.set_clip_area(1, 2, 3, 4);\n", "")], None),
    ("server not covered", "sources/server/game.cpp", [("r.set_clip_area(1, 2, 3, 4);\n", "")], None),
    ("markdown not covered", "sources/client/notes.md", [("r.set_clip_area(1, 2, 3, 4);\n", "")], None),
    ("scratch copy not covered", ".claude/scratch/x/sources/client/a.cpp", [("r.set_clip_area(1, 2, 3, 4);\n", "")], None),
    ("prefix must be a whole segment", "sources/client_tools/a.cpp", [("r.set_clip_area(1, 2, 3, 4);\n", "")], None),
]


def run_self_test():
    """[(name, ok, detail)] for every case."""
    out = []
    for name, rel, pairs, want in SELF_TEST:
        hit = classify(rel, pairs)
        if want is None:
            ok = hit is None
        else:
            ok = hit is not None and all(hit.get(k) == v for k, v in want.items())
        if ok and hit is not None:
            message(hit)  # must format without raising
        out.append((name, ok, "" if ok else "got %r" % (hit,)))
    return out
