#pragma once
#include "dialog_box.h"
#include <string_view>

class DialogBox_NpcTalk : public IDialogBox
{
public:
	DialogBox_NpcTalk(CGame* game);
	~DialogBox_NpcTalk() override = default;

	void on_draw() override;
	bool on_click() override;
	PressResult on_press() override;

	bool on_enable(int type, int64_t v1, int v2, std::string_view string) override;
	bool on_disable() override;

	enum class mode : uint8_t
	{
		ok_only = 0,
		accept_decline = 1,
		next = 2,
	};

	mode m_mode{mode::ok_only};
	short m_scroll_view{};
	int m_text_line_count{};
	int m_dialog_id{};

private:
	/// <summary>Fills the talk text (m_msg_text_list2) with the server text a localization key names, one row per line; returns the row count.</summary>
	/// <tags>npc talk, quest, localization, server text</tags>
	int load_talk_text(std::string_view key);

	void draw_buttons(short sX, short sY);
	void draw_text_content(short sX, short sY);
	void draw_scroll_bar(short sX, short sY, int total_lines);
	void handle_scroll_bar_drag(short sX, short sY, short mouse_x, short mouse_y, int total_lines, char lb);

	wrapped_lines m_rows;   // m_msg_text_list2 as drawn

	// The rows above the buttons: the 16th (y 282) would reach into them (y 292). In next mode the 15th (y 267..282)
	// shares its height with "Next" (x 190, y 270)
	static constexpr int visible_rows = 15;
	static constexpr ui_rect btn_left{30, 292, 75, 21};
	static constexpr ui_rect btn_right{154, 292, 75, 21};
	static constexpr ui_rect link_next{190, 296, 89, 21};
	static constexpr ui_rect area_scroll{240, 40, 21, 281};
};
