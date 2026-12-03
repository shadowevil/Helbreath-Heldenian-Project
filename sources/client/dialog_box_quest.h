#pragma once
#include "dialog_box.h"
#include <string>
#include <string_view>

class DialogBox_Quest : public IDialogBox
{
public:
	DialogBox_Quest(CGame* game);
	~DialogBox_Quest() override = default;

	void on_draw() override;
	bool on_click() override;
	bool on_enable(int type, int64_t v1, int v2, std::string_view string) override;

	enum class mode : uint8_t
	{
		details = 1,
		unavailable = 2,
	};
	mode m_mode{mode::details};

private:
	void draw_details(short sX, short sY, short size_x);
	void draw_hunt(short sX, short sY, short size_x);
	void draw_go_place(short sX, short sY, short size_x);
	/// <summary>Returns the name of the one who gave the quest; empty when it is not known.</summary>
	/// <tags>quest, npc name</tags>
	std::string quest_giver() const;
	/// <summary>Draws where the quest is and its contribution reward.</summary>
	/// <tags>quest, map name</tags>
	void draw_place(short sX, short sY, short size_x);

	static constexpr ui_rect btn_ok{154, 293, 75, 19};
};
