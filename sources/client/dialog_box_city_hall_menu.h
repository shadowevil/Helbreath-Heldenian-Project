#pragma once
#include "dialog_box.h"
#include <string>
#include <string_view>

class DialogBox_CityHallMenu : public IDialogBox
{
public:
	DialogBox_CityHallMenu(CGame* game);
	~DialogBox_CityHallMenu() override = default;

	void on_draw() override;
	bool on_click() override;

	enum class mode : uint8_t
	{
		main_menu = 0,
		citizenship_warning = 1,
		offering_citizenship = 2,
		citizenship_success = 3,
		citizenship_failed = 4,
		reward_gold = 5,
		hero_items = 7,
		cancel_quest = 8,
		change_play_mode = 9,
		teleport_menu = 10,
		hero_item_confirm = 11,
	};
	mode m_mode{mode::main_menu};
	int m_hero_item_id{};

private:
	// Mode 0 menu link rects (dialog-relative)
	static constexpr ui_rect link_citizenship{36, 71, 184, 24};
	static constexpr ui_rect link_reward_gold{36, 96, 184, 24};
	static constexpr ui_rect link_hero_items{36, 121, 184, 24};
	static constexpr ui_rect link_cancel_quest{36, 146, 184, 24};
	static constexpr ui_rect link_change_playmode{36, 171, 184, 24};
	static constexpr ui_rect link_teleport{36, 196, 184, 24};
	static constexpr ui_rect link_crusade_role{36, 221, 184, 24};
	/// <summary>What the server charges for a Hero's Combatant Cape, in enemy kills (ItemManager::hero_combatant_cape_kills).</summary>
	static constexpr int hero_combatant_cape_kills = 500;
	static constexpr int hero_row_height = 15;
	static constexpr int hero_row_top(int row) { return 95 + row * 26; }
	static std::string hero_combatant_cape_text();
	void DrawMode0_MainMenu(short sX, short sY, short size_x);
	void DrawMode1_CitizenshipWarning(short sX, short sY, short size_x);
	void DrawMode2_OfferingCitizenship(short sX, short sY, short size_x);
	void DrawMode3_CitizenshipSuccess(short sX, short sY, short size_x);
	void DrawMode4_CitizenshipFailed(short sX, short sY, short size_x);
	void DrawMode5_RewardGold(short sX, short sY, short size_x);
	void DrawMode7_HeroItems(short sX, short sY, short size_x);
	void DrawMode8_CancelQuest(short sX, short sY, short size_x);
	void DrawMode9_ChangePlayMode(short sX, short sY, short size_x);
	void DrawMode10_TeleportMenu(short sX, short sY, short size_x);
	void DrawMode11_HeroItemConfirm(short sX, short sY, short size_x);
	/// <summary>Draws one centred line of the menu.</summary>
	/// <tags>city hall, text line</tags>
	void draw_line(short sX, int y, short size_x, std::string_view text, hb::client::dialog_text::role::type role);
	void draw_link(const ui_rect& area, short sX, int y, short size_x, std::string_view text);
	/// <summary>Draws a menu link, lit under the mouse and greyed out when not enabled.</summary>
	/// <tags>city hall, menu link</tags>
	void draw_menu_link(bool enabled, const ui_rect& area, short sX, int y, short size_x, std::string_view text);
	/// <summary>Draws a hero item's row, lit under the mouse and greyed out when not enabled.</summary>
	/// <tags>city hall, hero item</tags>
	void draw_hero_item(bool enabled, short sX, short sY, short size_x, int row, std::string_view text);
	/// <summary>True when the mouse is in the button at btn_x of the bottom row, its edges included.</summary>
	/// <tags>city hall, yes no buttons, hit test</tags>
	bool mouse_on_button(short sX, short sY, int btn_x) const;
	/// <summary>True when the mouse is in the OK button of the citizenship result pages, its top and bottom rows not included.</summary>
	/// <tags>city hall, ok button, hit test</tags>
	bool mouse_on_ok(short sX, short sY) const;
	/// <summary>Draws the Yes and No buttons, lit under the mouse.</summary>
	/// <tags>city hall, yes no buttons</tags>
	void draw_yes_no(short sX, short sY);
	/// <summary>Draws the OK button of the citizenship result pages, lit under the mouse.</summary>
	/// <tags>city hall, ok button</tags>
	void draw_ok(short sX, short sY);
	/// <summary>Opens the confirm page for the cape of the player's side when its row is clicked.</summary>
	bool click_hero_cape(short sX, short sY, int row, int aresden_id, int elvine_id, std::string_view name);
	/// <summary>Opens the confirm page for the item when its row is clicked. Four ids in a row: Aresden male and female, Elvine male and female.</summary>
	/// <tags>city hall, hero item</tags>
	bool click_hero_item(short sX, short sY, int row, int first_id, std::string_view name);


	bool on_click_mode0(short sX, short sY);
	bool on_click_mode1(short sX, short sY);
	bool OnClickMode3_4(short sX, short sY);
	bool on_click_mode5(short sX, short sY);
	bool on_click_mode7(short sX, short sY);
	bool on_click_mode8(short sX, short sY);
	bool on_click_mode9(short sX, short sY);
	bool on_click_mode10(short sX, short sY);
	bool on_click_mode11(short sX, short sY);
	std::string m_cTakeHeroItemName;
};
