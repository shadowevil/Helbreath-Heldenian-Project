"""F1: no nearest-neighbour scaling of the UI or the screen (user, 2026-11-27, d-050 in
.claude/docs/decisions/ui-look.md): "We shouldn't need to be using nearest neighbor scaling
anywhere" / "At least UI/screen scale wise".

Meaning: whatever scales the UI or the whole screen to the window filters smoothly (bilinear). Code
that ADDS a nearest or point sampling choice to the client, the SFML backend or the graphics
protocol is flagged for a look. The hook cannot tell a UI/screen path from a legitimate non-scaling
use (a pixel-art world sprite, an atlas that must not bleed, an internal render target), so it is a
nudge, never a verdict; the measurement method (nearest-neighbour downsampling to compare against
3.82) is not rendering and is not covered (it lives in Python tools, outside the prefixes).

Checked on the ADDED text of a Write, Edit or MultiEdit to a C++ file under PREFIXES: tokens in
comments and string literals are ignored, and a token already in the replaced text does not count.

classify() is pure; the live hook and the replay both call it. Nothing here names a project beyond
the anchored prefixes in PREFIXES.
"""
import re
from collections import Counter

RULE_ID = "F1"
PREFIXES = ("sources/client/", "sources/sfml_engine/", "sources/dependencies/shared/render/")
EXTS = (".cpp", ".cc", ".cxx", ".c", ".h", ".hpp", ".hxx", ".inl", ".ipp")

# One scan, leftmost match wins: comments and string literals first (skipped), then the tokens.
_TOKEN = re.compile(r'''
 (?P<skip>\b(?:u8|u|U|L)?R"(?P<rd>[^()\s\\"]{0,16})\(.*?\)(?P=rd)"|//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*')
|(?P<tf>\btexture_filter\s*::\s*nearest\b)
|(?P<sm>\b(?:set_smooth|setSmooth)\s*\(\s*(?:false|0)\s*\))
|(?P<nf>\b\w*nearest_filter\s*=\s*true\b)
|(?P<up>\b(?:set_upscale_smoothing(?:_enabled)?\s*\(\s*(?:false|0)\s*\)|\w*upscale_smoothing\s*=\s*false\b))
|(?P<api>\b(?:GL_NEAREST\w*|SDL_SCALEMODE_NEAREST|SDL_ScaleModeNearest|D3DTEXF_POINT|D3D11_FILTER_MIN_MAG_MIP_POINT|D3D12_FILTER_MIN_MAG_MIP_POINT)\b)
''', re.S | re.X)

MSG = ("F1: %s adds a nearest-neighbour sampling choice (%s). d-050: no UI or screen scaling path "
       "uses nearest filtering; whatever scales the UI or the whole screen to the window filters "
       "smoothly. If this is not a UI or screen scale (pixel-art world sprite, atlas that must not "
       "bleed, internal target), say so in the ticket; otherwise use texture_filter::smooth.")


def applies(rel):
    """True for a C++ source or header under PREFIXES (relative path, forward slashes)."""
    if not rel:
        return False
    r = rel.replace("\\", "/").lower()
    return r.endswith(EXTS) and any(r.startswith(p) for p in PREFIXES)


def tokens(text):
    """Nearest-sampling tokens in `text` as [(kind, token)], comments and strings ignored."""
    out = []
    for m in _TOKEN.finditer(text or ""):
        if m.group("skip") is not None:
            continue
        if m.group("tf"):
            out.append(("texture_filter", "texture_filter::nearest"))
        elif m.group("sm"):
            out.append(("set_smooth_false", re.sub(r"\s+", "", m.group("sm"))))
        elif m.group("nf"):
            out.append(("nearest_flag", re.sub(r"\s+", "", m.group("nf"))))
        elif m.group("up"):
            out.append(("upscale_off", re.sub(r"\s+", "", m.group("up"))))
        elif m.group("api"):
            out.append(("api_nearest", m.group("api")))
    return out


def classify(rel, pairs):
    """The hit for one write, or None. `pairs` is [(new_text, old_text)]: the text written and the
    text it replaced ('' for a new file or an unknown original). Counts tokens that are net new."""
    if not applies(rel):
        return None
    added = Counter()
    for new, old in pairs:
        added.update(Counter(tokens(new)) - Counter(tokens(old)))
    if not added:
        return None
    kinds = sorted({k for k, _ in added})
    samples = ["%s:%s" % kt for kt in sorted(added)][:3]
    return {"rule": RULE_ID, "path": rel.replace("\\", "/"), "n_added": sum(added.values()),
            "kinds": kinds, "samples": samples}


def message(hit):
    return MSG % (hit["path"], ", ".join(hit["kinds"]))


C = "sources/client/panel_kit.cpp"
E = "sources/sfml_engine/sfml_renderer.cpp"
# (name, rel, [(new, old)], expected subset of the hit or None)
SELF_TEST = [
    ("texture_filter nearest fires", C,
     [("r.create_texture_from_file(p, hb::shared::render::texture_filter::nearest);\n", "")],
     {"kinds": ["texture_filter"]}),
    ("texture_filter spaced scope fires", C, [("texture_filter :: nearest\n", "")], {"kinds": ["texture_filter"]}),
    ("sfml setSmooth false fires", E, [("m_world_target.setSmooth(false);\n", "")], {"kinds": ["set_smooth_false"]}),
    ("spaced setSmooth( false ) fires", E, [("tex.setSmooth( false );\n", "")], {"kinds": ["set_smooth_false"]}),
    ("protocol set_smooth false fires", "sources/dependencies/shared/render/texture.h",
     [("t->set_smooth(false);\n", "")], {"kinds": ["set_smooth_false"]}),
    ("setSmooth zero fires", E, [("t.setSmooth(0);\n", "")], {"kinds": ["set_smooth_false"]}),
    ("nearest flag member fires", C, [("params.m_nearest_filter = true;\n", "")], {"kinds": ["nearest_flag"]}),
    ("nearest flag plain name fires", C, [("p.nearest_filter=true;\n", "")], {"kinds": ["nearest_flag"]}),
    ("upscale smoothing off call fires", C, [("renderer.set_upscale_smoothing(false);\n", "")],
     {"kinds": ["upscale_off"]}),
    ("upscale smoothing enabled-off fires", C, [("cfg.set_upscale_smoothing_enabled(false);\n", "")],
     {"kinds": ["upscale_off"]}),
    ("upscale member false fires", "sources/sfml_engine/sfml_renderer.h", [("bool m_upscale_smoothing = false;\n", "")],
     {"kinds": ["upscale_off"]}),
    ("gl nearest fires", E, [("glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);\n", "")],
     {"kinds": ["api_nearest"]}),
    ("gl nearest mipmap fires", E, [("x = GL_NEAREST_MIPMAP_LINEAR;\n", "")], {"kinds": ["api_nearest"]}),
    ("sdl nearest scale mode fires", E, [("SDL_SetTextureScaleMode(t, SDL_SCALEMODE_NEAREST);\n", "")],
     {"kinds": ["api_nearest"]}),
    ("d3d point filter fires", E, [("d.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;\n", "")], {"kinds": ["api_nearest"]}),
    ("header file fires", "sources/client/hud_kit.h", [("x.setSmooth(false);\n", "")], {"kinds": ["set_smooth_false"]}),
    ("two kinds counted", E, [("a.setSmooth(false);\nb.setSmooth(false);\np.m_nearest_filter = true;\n", "")],
     {"n_added": 3, "kinds": ["nearest_flag", "set_smooth_false"]}),
    ("backslash path fires", "sources\\client\\panel_kit.cpp", [("t.setSmooth(false);\n", "")],
     {"path": "sources/client/panel_kit.cpp"}),
    ("new use beside an old one fires", E,
     [("a.setSmooth(false);\nb.setSmooth(false);\n", "a.setSmooth(false);\n")], {"n_added": 1}),
    ("code after a comment on the same line fires", E, [("/* x */ t.setSmooth(false);\n", "")],
     {"kinds": ["set_smooth_false"]}),
    ("raw string then real use fires", E, [('auto s = R"x(setSmooth(false))x"; t.setSmooth(false);\n', "")],
     {"n_added": 1}),
    # --- must not fire
    ("smooth filter silent", C,
     [("r.create_texture_from_file(p, hb::shared::render::texture_filter::smooth);\n", "")], None),
    ("setSmooth true silent", E, [("t.setSmooth(true);\n", "")], None),
    ("setSmooth variable silent", E, [("t.setSmooth(smooth);\nm_font.setSmooth(m_font_smoothing);\n", "")], None),
    ("set_smooth variable silent", E, [("set_smooth(filter == texture_filter::smooth);\n", "")], None),
    ("nearest flag false silent", C, [("params.m_nearest_filter = false;\n", "")], None),
    ("nearest flag compare silent", C, [("if (params.m_nearest_filter == true) {}\nbool b = !nearest_filter;\n", "")], None),
    ("upscale smoothing on silent", C, [("renderer.set_upscale_smoothing(true);\nm_upscale_smoothing = true;\n", "")], None),
    ("upscale smoothing variable silent", C, [("renderer.set_upscale_smoothing(enabled);\n", "")], None),
    ("default parameter silent", "sources/dependencies/shared/render/renderer.h",
     [("texture_filter filter = texture_filter::smooth) = 0;\n", "")], None),
    ("nearest word as identifier silent", C,
     [("const resolution_option* nearest = nearest_resolution(o, w, h);\n", "")], None),
    ("line comment silent", E, [("// uses nearest filtering: texture_filter::nearest, setSmooth(false)\n", "")], None),
    ("trailing comment silent", E, [("int x = 1; // m_world_target.setSmooth(false)\n", "")], None),
    ("block comment silent", E, [("/* GL_NEAREST and\n   m_nearest_filter = true */\n", "")], None),
    ("string literal silent", C, [('log("texture_filter::nearest failed; setSmooth(false)");\n', "")], None),
    ("raw string silent", C, [('auto s = R"(t.setSmooth(false); GL_NEAREST)";\n', "")], None),
    ("old use untouched silent", E, [("t.setSmooth(false);\nint y = 2;\n", "t.setSmooth(false);\nint y = 1;\n")], None),
    ("removing a use silent", E, [("t.setSmooth(true);\n", "t.setSmooth(false);\n")], None),
    ("SFML vendored headers not covered", "sources/dependencies/SFML/include/SFML/Graphics/Texture.hpp",
     [("void setSmooth(bool smooth); t.setSmooth(false);\n", "")], None),
    ("server not covered", "sources/server/game.cpp", [("t.setSmooth(false);\n", "")], None),
    ("python tool not covered", "tools/compare_382.py", [("img.resize(s, Image.NEAREST)\n", "")], None),
    ("build file not covered", "sources/client/CMakeLists.txt", [("# nearest texture_filter::nearest\n", "")], None),
    ("scratch copy not covered", ".claude/scratch/x/sources/client/a.cpp", [("t.setSmooth(false);\n", "")], None),
    ("prefix must be a whole segment", "sources/client_tools/a.cpp", [("t.setSmooth(false);\n", "")], None),
    ("empty text silent", C, [("", "")], None),
    ("no pairs silent", C, [], None),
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
