#pragma once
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
