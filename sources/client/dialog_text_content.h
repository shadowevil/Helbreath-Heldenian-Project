#pragma once

#include <string_view>

class CGame;

namespace hb::client
{
	/// <summary>Loads localized guide text for the specified dialog ID.</summary>
	void load_text_dlg_contents(CGame* game, int type);

	/// <summary>Replaces the dialog text with the supplied lines.</summary>
	void set_dialog_text(CGame* game, std::string_view text);

	/// <summary>Resolves the game message table from the localization catalog.</summary>
	void load_game_msg_text_contents(CGame* game);
}
