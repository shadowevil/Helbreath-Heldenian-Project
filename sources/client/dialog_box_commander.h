#pragma once
#include "dialog_box.h"
#include <string_view>

class DialogBox_Commander : public IDialogBox
{
public:
	DialogBox_Commander(CGame* game);
	~DialogBox_Commander() override = default;

	void on_update() override;
	void on_draw() override;
	bool on_click() override;

	enum class mode : uint8_t
	{
		main = 0,
		set_tp = 1,
		use_tp = 2,
		summon = 3,
		set_construct = 4,
	};

	mode m_mode{mode::main};
	int m_selected_faction{};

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
	void draw_set_tp(short sX, short sY);
	void draw_use_tp(short sX, short sY);
	void draw_summon(short sX, short sY);
	void draw_summon_icons(short sX, short sY);
	void draw_summon_hover_aresden(short sX, short sY);
	void draw_summon_hover_elvine(short sX, short sY);
	void draw_summon_text(short sX, short sY);
	void draw_set_construct(short sX, short sY);
	void draw_map(short sX, short sY);
	map_view status_map_view() const;
	/// <summary>Returns the place on the status map of a tile, in px from the map's corner.</summary>
	/// <tags>crusade, status map</tags>
	static hb::client::kit_point to_map(const map_view& view, int x, int y);
	void draw_map_markers(short sX, short sY, const map_view& view);
	void draw_structure(short sX, short sY, const map_view& view, int i);
	void draw_map_readout(short sX, short sY, const map_view& view);
	void draw_button_hover(int x, int y, int frame, std::string_view hint);
	/// <summary>Draws a war unit's hints, and its lit button when the player has its cost in construction points.</summary>
	/// <tags>crusade, war unit, tooltip</tags>
	void draw_unit_hover(int x, int y, int frame, int cost, std::string_view name, std::string_view detail);

	void click_main();
	void click_set_tp();
	void click_use_tp();
	void click_summon();
	void click_set_construct();
	void open_help(int text_id);
	/// <summary>Asks the server for the unit when the mouse is in its button and the player has its cost, and closes the dialog.</summary>
	/// <tags>crusade, war unit, summon request</tags>
	void click_unit(const ui_rect& area, int cost, int16_t unit_type);

	// Toolbar buttons (mode 0)
	static constexpr ui_rect btn_set_tp{20, 340, 47, 53};
	static constexpr ui_rect btn_use_tp{70, 340, 47, 53};
	static constexpr ui_rect btn_summon{120, 340, 47, 53};
	static constexpr ui_rect btn_set_construct{170, 340, 47, 53};
	// Shared toolbar buttons (multiple modes)
	static constexpr ui_rect btn_back{194, 340, 47, 53};
	static constexpr ui_rect btn_help{244, 340, 47, 53};
	// Unit buttons (mode 3: summon)
	static constexpr ui_rect btn_unit_1{20, 220, 47, 51};
	static constexpr ui_rect btn_unit_2{70, 220, 46, 51};
	static constexpr ui_rect btn_unit_3{120, 220, 46, 51};
	static constexpr ui_rect btn_unit_4{170, 220, 46, 51};
	// Faction selection links (mode 3)
	static constexpr ui_rect link_faction_1{20, 141, 361, 19};
	static constexpr ui_rect link_faction_2{20, 161, 361, 14};
	// Map area (modes 1, 4 for clicks; 0,1,2,4 for display)
	static constexpr ui_rect area_map{15, 60, 279, 273};
};
