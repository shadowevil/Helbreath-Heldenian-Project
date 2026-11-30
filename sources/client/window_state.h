// window_state.h: The window's state as the player switches it

#pragma once

class CGame;

namespace hb::client
{
	/// <summary>Alt+Enter flips windowed to the last fullscreen mode (borderless when none).</summary>
	/// <tags>window, fullscreen, alt enter, display mode</tags>
	/// <remarks>The player's own act, so nothing is kept-or-reverted: the result is saved at once. Not while the system
	/// menu's keep-or-revert popup asks. The Enter is hidden from the screens until it is released so it opens no chat
	/// and submits no form.</remarks>
	void update_alt_enter(CGame* game);
}
