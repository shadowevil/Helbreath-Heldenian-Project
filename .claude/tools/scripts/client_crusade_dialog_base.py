"""Part 4: crusade_dialog base (commander, constructor, soldier), city hall helpers. apply5.py [--write]"""
import pathlib
import re
import sys

CL = pathlib.Path(r"C:\Users\ShadowEvil\source\Helbreath-Heldenian-Project\sources\client")
out = {}
EOL = {}


def load(n):
    b = (CL / n).read_bytes()
    assert b.count(b"\r\n") in (0, b.count(b"\n")), n
    EOL[n] = "\r\n" if b"\r\n" in b else "\n"
    return b.decode("utf-8").replace("\r\n", "\n")


def once(t, a, b, n=1):
    assert t.count(a) == n, (a, t.count(a))
    return t.replace(a, b)


def func(t, cls, name):
    m = re.search(r"^\w+ " + cls + "::" + name + r"\(.*?^}\n\n?", t, re.S | re.M)
    assert m, name
    return m.group(0)


NAMES = {"commander": "DialogBox_Commander", "constructor": "DialogBox_Constructor", "soldier": "DialogBox_Soldier"}
src = {k: load(f"dialog_box_{k}.cpp") for k in NAMES}
bodies = {}
for k, cls in NAMES.items():
    t = src[k]
    fns = ["draw_map_readout", "open_help"] + ([] if k == "commander" else ["draw_structure", "draw_button"])
    for f in fns:
        b = func(t, cls, f)
        t = t.replace(b, "")
        b = b.replace(cls + "::", "").rstrip("\n").replace("std::string coordBuf;\n\tcoordBuf =", "auto coordBuf =")
        assert bodies.setdefault(f, b) == b, (k, f)
    if k != "commander":
        t = once(t, "draw_structure(sX, sY, view, i);", "draw_mana_stone(sX, sY, view, i);")
    t = once(t, ": IDialogBox(", ": crusade_dialog(")
    src[k] = out[f"dialog_box_{k}.cpp"] = t.rstrip("\n") + "\n"
    h = load(f"dialog_box_{k}.h")
    h = once(h, f"class {cls} : public IDialogBox", f"class {cls} : public crusade_dialog")
    h = once(h, '#include "dialog_box.h"\n#include "crusade_map.h"\n', '#include "crusade_dialog.h"\n#include "crusade_map.h"\n')
    h = once(h, "\tvoid draw_map_readout(short sX, short sY, const hb::client::crusade_map::map_view& view);\n", "")
    h = once(h, "\tvoid open_help(int text_id);\n", "")
    if k != "commander":
        h = once(h, "\tvoid draw_structure(short sX, short sY, const hb::client::crusade_map::map_view& view, int i);\n", "")
        h = once(h, "\tvoid draw_button(const ui_rect& area, int x, int y, int hover_frame, int frame);\n", "")
    out[f"dialog_box_{k}.h"] = h

b = bodies["draw_structure"]
stone = once(b, """	switch (m_game->on_game()->m_crusade_structure_info[i].type) {
	case 42:
		draw_new_dialog_box(InterfaceNdCrusade, sX + at.x + 15, sY + at.y + 60, 40);
		break;
	}
""", "\tdraw_new_dialog_box(InterfaceNdCrusade, sX + at.x + 15, sY + at.y + 60, 40);\n")
stone = once(stone, "void draw_structure(", "void draw_mana_stone(")


def member(x):
    assert x.startswith("void ")
    return "void crusade_dialog::" + x[5:]


out["crusade_dialog.cpp"] = """#include "crusade_dialog.h"
#include "game.h"
#include "sprite_id.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "input.h"
#include "screen_on_game.h"
#include "audio_manager.h"
#include <format>
#include <string>

using namespace hb::client::sprite_id;

""" + "\n\n".join(member(x) for x in (stone, bodies["draw_map_readout"], bodies["draw_button"], bodies["open_help"])) + "\n"
out["crusade_dialog.h"] = """#pragma once
#include "dialog_box.h"
#include "crusade_map.h"

/// <summary>What the crusade map dialogs (commander, constructor, soldier) share.</summary>
/// <tags>crusade, status map, commander, constructor, soldier</tags>
class crusade_dialog : public IDialogBox
{
protected:
	using IDialogBox::IDialogBox;

	/// <summary>Draws the mark of a structure that is a mana stone on the status map; i is its place in the structure list.</summary>
	/// <tags>crusade, status map, mana stone</tags>
	void draw_mana_stone(short sX, short sY, const hb::client::crusade_map::map_view& view, int i);
	/// <summary>Draws the tile under the mouse beside the mouse, kept 30 tiles inside the map.</summary>
	/// <tags>crusade, status map, coordinates</tags>
	void draw_map_readout(short sX, short sY, const hb::client::crusade_map::map_view& view);
	/// <summary>Draws a toolbar button, in its hover frame when the mouse is in area.</summary>
	/// <tags>crusade, toolbar button</tags>
	void draw_button(const ui_rect& area, int x, int y, int hover_frame, int frame);
	/// <summary>Opens the text dialog on a help text, with the click sound.</summary>
	/// <tags>crusade, help, text dialog</tags>
	void open_help(int text_id);
};
"""

# City hall
n = "dialog_box_city_hall_menu.cpp"
t = load(n)
pre, post = t.split("void DialogBox_CityHallMenu::draw_line(", 1)
i = post.index("\n}\n")
line_body, post = post[:i], post[i:]
post, c = re.subn(r"hb::shared::text::draw_text_aligned\(GameFont::Default, sX, (sY \+ \d+), \(sX \+ size_x\) - \(sX\), 15, (\w+), hb::client::dialog_text::style\((hb::client::dialog_text::role::\w+)\), hb::shared::text::Align::TopCenter\);",
                  r"draw_line(sX, \1, size_x, \2, \3);", post)
print("draw_line sites", c)
t = pre + "void DialogBox_CityHallMenu::draw_line(" + line_body + post
assert t.count("draw_text_aligned(") == 1

IN = "(mouse_x >= sX + ui_layout::{0}_btn_x) && (mouse_x <= sX + ui_layout::{0}_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y)"
OK = "(mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y > sY + ui_layout::btn_y) && (mouse_y < sY + ui_layout::btn_y + ui_layout::btn_size_y)"


def button(side, hit, lit, unlit):
    return (f"\tif ({hit})\n\t\thb::client::draw_text_button(m_game, sX + ui_layout::{side}_btn_x, sY + ui_layout::btn_y, {lit});\n"
            f"\telse\n\t\thb::client::draw_text_button(m_game, sX + ui_layout::{side}_btn_x, sY + ui_layout::btn_y, {unlit});\n")


yes_no = button("left", IN.format("left"), 19, 18) + "\n" + button("right", IN.format("right"), 3, 2)
ok_btn = button("right", OK, 1, 0)
t = once(t, yes_no, "\tdraw_yes_no(sX, sY);\n", 5)
t = once(t, ok_btn, "\tdraw_ok(sX, sY);\n", 2)
t = once(t, f"if ({IN.format('left')})", "if (mouse_on_button(sX, sY, ui_layout::left_btn_x))", 5)
t = once(t, f"if ({IN.format('right')})", "if (mouse_on_button(sX, sY, ui_layout::right_btn_x))", 5)
t = once(t, f"if ({OK})", "if (mouse_on_ok(sX, sY))")
yes_no = yes_no.replace(IN.format("left"), "mouse_on_button(sX, sY, ui_layout::left_btn_x)").replace(IN.format("right"), "mouse_on_button(sX, sY, ui_layout::right_btn_x)")
ok_btn = ok_btn.replace(OK, "mouse_on_ok(sX, sY)")
MX = "\tshort mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());\n\tshort mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());\n"
parts = re.split(r"(?m)^(?=(?:void|bool) DialogBox_CityHallMenu::)", t)
drop = 0
for k, p in enumerate(parts):
    if MX in p and "mouse_x" not in p.replace(MX, "") and "mouse_y" not in p.replace(MX, ""):
        parts[k] = p.replace(MX, "").replace("{\n\n", "{\n", 1)
        drop += 1
print("unused mouse pairs dropped", drop)
t = "".join(parts)
new = ("bool DialogBox_CityHallMenu::mouse_on_button(short sX, short sY, int btn_x) const\n{\n" + MX
       + "\treturn " + IN.format("left").replace("ui_layout::left_btn_x", "btn_x") + ";\n}\n\n"
       + "bool DialogBox_CityHallMenu::mouse_on_ok(short sX, short sY) const\n{\n" + MX + "\treturn " + OK + ";\n}\n\n"
       + "void DialogBox_CityHallMenu::draw_yes_no(short sX, short sY)\n{\n" + yes_no + "}\n\n"
       + "void DialogBox_CityHallMenu::draw_ok(short sX, short sY)\n{\n" + ok_btn + "}\n\n")
t = once(t, "void DialogBox_CityHallMenu::DrawMode1_CitizenshipWarning(", new + "void DialogBox_CityHallMenu::DrawMode1_CitizenshipWarning(")
a = t.index("\tif ((m_game->on_game()->m_is_crusade_mode == false) && player().m_citizen && (player().m_pk_count == 0))\n\t{\n\t\tif (player().m_hunter == true)")
e = t.index("\tdraw_menu_link((m_game->on_game()->m_is_crusade_mode == false) && player().m_citizen", a)
t = (t[:a] + "\tdraw_menu_link((m_game->on_game()->m_is_crusade_mode == false) && player().m_citizen && (player().m_pk_count == 0) && ((player().m_hunter == true) || (player().m_level < 100)),\n"
     + "\t\tlink_change_playmode, sX, sY + 170, size_x, DRAW_DIALOGBOX_CITYHALL_MENU56);\n" + t[e:])
out[n] = t
h = load("dialog_box_city_hall_menu.h")
out["dialog_box_city_hall_menu.h"] = once(h, "\tbool click_hero_cape(", """	/// <summary>True when the mouse is in the button at btn_x of the bottom row, its edges included.</summary>
	/// <tags>city hall, yes no buttons, hit test</tags>
	bool mouse_on_button(short sX, short sY, int btn_x) const;
	/// <summary>True when the mouse is in the OK button of the citizenship result pages, its top and bottom rows not included.</summary>
	/// <tags>city hall, ok button, hit test</tags>
	bool mouse_on_ok(short sX, short sY) const;
	/// <summary>Draws the Yes and No buttons, lit under the mouse.</summary>
	/// <tags>city hall, yes no buttons</tags>
	void draw_yes_no(short sX, short sY);
	/// <summary>Draws the OK button of the citizenship result pages, lit under the mouse.</summary>
	/// <tags>city hall, ok button</tags>
	void draw_ok(short sX, short sY);
	bool click_hero_cape(""")

# Project files
p = load("Client.vcxproj")
p = once(p, '    <ClInclude Include="crusade_map.h" />\n', '    <ClInclude Include="crusade_dialog.h" />\n    <ClInclude Include="crusade_map.h" />\n')
out["Client.vcxproj"] = once(p, '    <ClCompile Include="dialog_box_commander.cpp" />\n', '    <ClCompile Include="crusade_dialog.cpp" />\n    <ClCompile Include="dialog_box_commander.cpp" />\n')
f = load("Client.vcxproj.filters")
for kind, at, name in (("ClInclude", "crusade_map.h", "crusade_dialog.h"), ("ClCompile", "dialog_box_commander.cpp", "crusade_dialog.cpp")):
    f = once(f, f'    <{kind} Include="{at}">\n', f'    <{kind} Include="{name}">\n      <Filter>DialogBox</Filter>\n    </{kind}>\n    <{kind} Include="{at}">\n')
out["Client.vcxproj.filters"] = f

for n, t in out.items():
    print(n, len(t))
    if "--write" in sys.argv:
        (CL / n).write_bytes(t.replace("\n", EOL.get(n, "\n")).encode("utf-8"))
