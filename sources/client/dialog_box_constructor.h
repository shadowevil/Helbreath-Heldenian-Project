#pragma once
#include "dialog_box.h"

class DialogBox_Constructor : public IDialogBox
{
public:
	DialogBox_Constructor(CGame* game);
	~DialogBox_Constructor() override = default;

	void on_update() override;
	void on_draw() override;
	bool on_click() override;

	enum class mode : uint8_t
	{
		main = 0,
		select_building = 1,
		teleport = 2,
	};

	mode m_mode{mode::main};

private:
	// The status map's size on screen and the size of the map it shows, in tiles (0 = not known)
	struct map_view
	{
		short size_x;
		short size_y;
		short map_x;
		short map_y;
	};

	void draw_main(short sX, short sY);
	void draw_select_building(short sX, short sY);
	void draw_teleport(short sX, short sY);
	void draw_map(short sX, short sY);
	map_view status_map_view() const;
	/// <summary>Returns the place on the status map of a tile, in px from the map's corner.</summary>
	/// <tags>crusade, status map</tags>
	static hb::client::kit_point to_map(const map_view& view, int x, int y);
	void draw_map_markers(short sX, short sY, const map_view& view);
	void draw_structure(short sX, short sY, const map_view& view, int i);
	void draw_map_readout(short sX, short sY, const map_view& view);
	void draw_button(const ui_rect& area, int x, int y, int hover_frame, int frame);

	void click_main();
	void click_select_building();
	void click_teleport();
	void open_help(int text_id);
	/// <summary>Asks the server for the unit when the mouse is in its button, and closes the dialog.</summary>
	/// <tags>crusade, war unit, summon request</tags>
	void click_building(const ui_rect& area, int16_t unit_type);

	// Mode 0 & 2: bottom toolbar buttons (y=340)
	static constexpr ui_rect btn_construct{20, 340, 47, 53};
	static constexpr ui_rect btn_set_tp{70, 340, 47, 53};
	static constexpr ui_rect btn_help_main{244, 340, 47, 53};
	static constexpr ui_rect btn_back_tp{194, 340, 47, 53};

	// Mode 1: building selection buttons (y=220)
	static constexpr ui_rect btn_building_1{20, 220, 47, 51};
	static constexpr ui_rect btn_building_2{70, 220, 46, 51};
	static constexpr ui_rect btn_building_3{120, 220, 46, 51};
	static constexpr ui_rect btn_building_4{170, 220, 46, 51};
	static constexpr ui_rect btn_back_build{194, 322, 47, 53};
	static constexpr ui_rect btn_help_build{244, 322, 47, 53};

	// Map overlay area
	static constexpr ui_rect area_map{15, 60, 279, 273};
};

namespace hb::client
{
	/// <summary>Says in the top message why the server refused a construction.</summary>
	/// <tags>crusade, construction, refusal, top message</tags>
	void cannot_construct(CGame* game, int code);
}
