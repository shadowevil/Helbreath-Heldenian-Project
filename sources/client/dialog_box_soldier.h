#pragma once
#include "dialog_box.h"
#include "crusade_map.h"

class DialogBox_Soldier : public IDialogBox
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
	void draw_structure(short sX, short sY, const hb::client::crusade_map::map_view& view, int i);
	void draw_map_readout(short sX, short sY, const hb::client::crusade_map::map_view& view);
	void draw_button(const ui_rect& area, int x, int y, int hover_frame, int frame);

	void click_overview();
	void click_teleport();
	void open_help(int text_id);

	static constexpr ui_rect btn_left{20, 340, 47, 53};
	static constexpr ui_rect btn_right{244, 340, 47, 53};
	static constexpr ui_rect btn_middle{194, 340, 47, 53};
	static constexpr ui_rect btn_tp_wide{20, 340, 97, 53};
	static constexpr ui_rect area_map{15, 60, 279, 273};
};
