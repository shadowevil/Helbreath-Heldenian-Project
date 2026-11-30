#pragma once

class CGame;

namespace hb::client
{
	/// <summary>Loads contents/contents{type}.txt into the game screen's dialog text list, one line per non-empty line of the file.</summary>
	/// <tags>text dialog, contents file, load</tags>
	void load_text_dlg_contents(CGame* game, int type);

	/// <summary>Loads contents/contents{type}.txt into the game screen's second dialog text list, one line per non-empty line of the file.</summary>
	/// <tags>text dialog, contents file, load, npc talk</tags>
	/// <returns>The number of lines loaded, or -1 when the file cannot be opened.</returns>
	int load_text_dlg_contents2(CGame* game, int type);

	/// <summary>Loads contents/gamemsglist.txt into the game message list, one entry per ';' or newline separated token.</summary>
	/// <tags>game messages, contents file, load</tags>
	void load_game_msg_text_contents(CGame* game);
}
