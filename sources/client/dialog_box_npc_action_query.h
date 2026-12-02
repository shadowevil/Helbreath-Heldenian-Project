#pragma once
#include "client_npc_config.h"
#include "dialog_box.h"
#include "item_slot_ref.h"
#include <cstdint>
#include <string>
#include <string_view>

class DialogBox_NpcActionQuery : public IDialogBox
{
public:
	DialogBox_NpcActionQuery(CGame* game);
	~DialogBox_NpcActionQuery() override = default;

	void on_update() override;
	void on_draw() override;
	bool on_click() override;

	bool on_enable(int type, int64_t v1, int v2, std::string_view string) override;
	bool on_disable() override;

	void enable_with_target(int mode, int64_t item_id, int owner_type,
		int action_type, int object_id,
		int target_x, int target_y,
		hb::client::npc_action_target_name target_name);
private:
	/// <summary>Resolves a configured NPC title or returns an opaque player name for the current target.</summary>
	std::string target_display_name() const;
	hb::client::npc_action_target_name m_target_name;

	void DrawMode0_NpcMenu(short sX, short sY);
	void DrawMode1_GiveToPlayer(short sX, short sY);
	void DrawMode2_SellToShop(short sX, short sY);
	void DrawMode3_DepositToWarehouse(short sX, short sY);
	void DrawMode4_TalkToNpcOrUnicorn(short sX, short sY);
	void DrawMode5_ShopWithSell(short sX, short sY);
	void DrawMode6_Gail(short sX, short sY);

	void draw_highlighted_text(short sX, short sY, std::string_view text, short mouse_x, short mouse_y, short hitX1, short hitX2, short hitY1, short hitY2);

	/// <summary>True in the modes where m_item_index is an inventory slot; in the others it is a dialog id.</summary>
	/// <tags>npc menu, item slot</tags>
	bool is_about_item() const;
	/// <summary>True when the menu is about an inventory item and its slot no longer holds it.</summary>
	/// <tags>npc menu, item slot</tags>
	bool item_slot_emptied() const;
	/// <summary>True when the mouse is inside the rectangle, in px from the dialog's corner, edges not included.</summary>
	/// <tags>npc menu, hit test</tags>
	bool mouse_on_link(int left, int right, int top, int bottom) const;
	bool click_npc_menu();
	bool click_give_to_player();
	bool click_sell_to_shop();
	bool click_deposit_to_warehouse();
	bool click_talk_to_npc();
	bool click_shop_with_sell();
	bool click_gail();
	/// <summary>Opens the NPC's dialog (m_item_index is its id) and closes this one.</summary>
	/// <tags>npc menu, shop</tags>
	void open_shop();
	/// <summary>Asks the server to talk to the NPC and shows message in the event list.</summary>
	/// <tags>npc menu, talk request</tags>
	void talk_to(std::string_view message);
	/// <summary>Talks to the NPC the menu stands for; does nothing for a dialog id without a talker.</summary>
	/// <tags>npc menu, talk request</tags>
	void talk_to_shop_npc();
	void talk_to_keeper();
	void send_give_item(uint16_t command);
	/// <summary>Sends the give or exchange request when the target is within 4 tiles, else shows too_far; closes the dialog.</summary>
	/// <tags>give item, exchange, request</tags>
	void give_to_player(uint16_t command, std::string_view too_far);
	void sell_item();
	void repair_item();
	void deposit_item();

	hb::client::item_slot_ref m_item;

public:
	enum class mode : uint8_t
	{
		npc_menu = 0,
		give_to_player = 1,
		sell_to_shop = 2,
		deposit_to_warehouse = 3,
		talk_to_npc = 4,
		shop_with_sell = 5,
		gail = 6,
	};
	mode m_mode{mode::npc_menu};
	int m_item_index{-1};
	int m_owner_type{};
	int m_action_type{};
	int m_object_id{};
	int m_target_x{};
	int m_target_y{};
};
