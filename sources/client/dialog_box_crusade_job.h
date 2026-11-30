#pragma once
#include "dialog_box.h"
#include <string_view>

class DialogBox_CrusadeJob : public IDialogBox
{
public:
	DialogBox_CrusadeJob(CGame* game);
	~DialogBox_CrusadeJob() override = default;

	void on_draw() override;
	bool on_click() override;

	bool on_enable(int type, int64_t v1, int v2, std::string_view string) override;

	enum class mode : uint8_t
	{
		select_job = 1,
		confirm = 2,
	};
	mode m_mode{mode::select_job};
	int m_npc_type{};

private:
	void draw_mode_select_job(short sX, short sY);
	void draw_mode_confirm(short sX, short sY);
	bool click_select_job();
	bool click_confirm();

	static constexpr ui_rect link_job_1{25, 151, 220, 13};
	static constexpr ui_rect link_job_2{25, 176, 220, 13};
	// "Help" is 35 px wide: 10 px left of its 3.82 place (210), so it and its hit rect end inside the panel (x 241)
	static constexpr int help_x = 200;
	static constexpr ui_rect btn_help{help_x + 1, 296, 40, 21};
	static constexpr ui_rect btn_ok{154, 293, 75, 19};

	// The text box, as 3.82 places it (wider than the panel, x 16..241: draw_aligned keeps the lines inside)
	static constexpr int text_x1 = 24;
	static constexpr int text_x2 = 246;

	/// <summary>Returns the confirm page's "Click here." link: its row moves down when the lines above it wrap.</summary>
	/// <tags>crusade, dialog layout, hit-testing</tags>
	ui_rect link_details() const { return {25, m_details_y + 1, 220, 13}; }
	int m_details_y = 160;   // the link's row, dialog-relative, set as the confirm page draws
};
