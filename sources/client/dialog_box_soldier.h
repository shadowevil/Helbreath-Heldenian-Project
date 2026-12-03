#pragma once
#include "crusade_dialog.h"
#include "crusade_map.h"

class DialogBox_Soldier : public crusade_dialog
{
public:
	DialogBox_Soldier(CGame* game);
	~DialogBox_Soldier() override = default;

	void on_update() override;
	void on_draw() override;
	bool on_click() override;

	enum class mode : uint8_t
	{
		overview = 0,
		teleport = 1,
	};
	mode m_mode{mode::overview};

private:
	void draw_overview(short sX, short sY);
	void draw_teleport(short sX, short sY);
	void draw_map(short sX, short sY);
	void draw_map_markers(short sX, short sY, const hb::client::crusade_map::map_view& view);

	void click_overview();
	void click_teleport();

	static constexpr ui_rect btn_left{20, 340, 47, 53};
	static constexpr ui_rect btn_right{244, 340, 47, 53};
	static constexpr ui_rect btn_middle{194, 340, 47, 53};
	static constexpr ui_rect btn_tp_wide{20, 340, 97, 53};
	static constexpr ui_rect area_map{15, 60, 279, 273};
};
