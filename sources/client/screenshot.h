// screenshot.h: Screenshot capture and saving

#pragma once

class CGame;

namespace hb::client
{
	/// <summary>Requests a screenshot, taken by on_render at the next rendered frame.</summary>
	/// <tags>screenshot, capture, print screen</tags>
	/// <remarks>The renderer captures the window mid-frame, so the save waits for the next rendered frame.</remarks>
	void create_screen_shot(CGame* game);

	/// <summary>Saves the finished frame as a PNG in save/ named by date, time and map, with the time drawn on it, and reports the file in the event list.</summary>
	/// <tags>screenshot, time stamp, png, helshot</tags>
	/// <remarks>Called by on_render before the present. The time stamp goes onto the saved image only, never the live frame.</remarks>
	void save_screen_shot(CGame* game);
}
