#pragma once
#include "dialog_box.h"
#include <string_view>

class DialogBox_CommandHallMenu : public IDialogBox
{
public:
	DialogBox_CommandHallMenu(CGame* game);
	~DialogBox_CommandHallMenu() override = default;

	void on_draw() override;
	bool on_click() override;

	enum class mode : uint8_t
	{
		main_menu = 0,
		teleport = 1,
		hire_soldier = 2,
		take_flag = 3,
		tutelary_angel = 4,
	};

	mode m_mode{mode::main_menu};

private:
	void draw_main_menu(short sX, short sY, short size_x);
	void draw_teleport(short sX, short sY, short size_x);
	void draw_hire_soldier(short sX, short sY, short size_x);
	void draw_take_flag(short sX, short sY, short size_x);
	void draw_tutelary_angel(short sX, short sY, short size_x);
	/// <summary>Draws a menu link, lit under the mouse.</summary>
	/// <tags>command hall, menu link</tags>
	void draw_link(const ui_rect& area, short sX, int y, short size_x, std::string_view text);
	/// <summary>Draws a soldier's link with its summon scroll's cost, greyed out during a crusade or without the cost in summon points.</summary>
	/// <tags>command hall, hire, menu link</tags>
	void draw_hire(const ui_rect& area, short sX, int y, short size_x, short scroll_id, std::string_view text);
	void draw_angel(const ui_rect& area, short sX, int y, short size_x, std::string_view text);

	bool click_main_menu();
	bool click_teleport();
	void click_hire_soldier();
	void click_take_flag();
	void click_tutelary_angel();
	/// <summary>Asks the server for the soldier's summon scroll (item 875-880), which it sells for construction points during a Heldenian (d-146).</summary>
	/// <tags>command hall, hire, summon scroll</tags>
	void click_hire(const ui_rect& area, short scroll_id);
	void click_angel(const ui_rect& area, uint8_t angel_id);

	// Menu link rows (shared X range, 25px row spacing)
	static constexpr ui_rect link_1{36, 71, 184, 24};
	static constexpr ui_rect link_2{36, 96, 184, 24};
	static constexpr ui_rect link_3{36, 121, 184, 24};
	static constexpr ui_rect link_4{36, 146, 184, 24};
	static constexpr ui_rect link_5{36, 171, 184, 24};
	static constexpr ui_rect link_6{36, 196, 184, 24};

	// Mode 3: take flag
	static constexpr ui_rect link_take_flag{35, 140, 186, 26};

	// Mode 4: angel options
	static constexpr ui_rect link_angel_str{36, 176, 184, 24};
	static constexpr ui_rect link_angel_dex{36, 201, 184, 24};
	static constexpr ui_rect link_angel_int{36, 226, 184, 24};
	static constexpr ui_rect link_angel_mag{36, 251, 184, 24};
};
