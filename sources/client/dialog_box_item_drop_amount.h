#pragma once
#include "client_npc_config.h"
#include "dialog_box.h"
#include "item_slot_ref.h"
#include <cstdint>
#include <string>
#include <string_view>

class DialogBox_ItemDropAmount : public IDialogBox
{
public:
	DialogBox_ItemDropAmount(CGame* game);
	~DialogBox_ItemDropAmount() override = default;

	void on_update() override;
	void on_draw() override;
	bool on_click() override;
	bool on_enable(int type, int64_t v1, int v2, std::string_view string) override;
	bool on_disable() override;

	enum class mode : uint8_t
	{
		input = 1,
		selected = 20,
	};

	mode m_mode{mode::input};
	short m_item_index{};
	hb::client::item_slot_ref m_item;
	int m_max_amount{};

	int m_drop_x{};
	int m_drop_y{};
	int m_drop_target_type{};
	int m_drop_target_id{};
	hb::client::npc_action_target_name m_target_name;

	/// <summary>Enter: reads the amount, closes the dialog and sends, lists or asks about that many of the item.</summary>
	/// <tags>amount dialog, drop, give, exchange, sell list, bank</tags>
	/// <remarks>The dialog closes before the slot is locked, because closing it unlocks the slot. It stays open when a skill is in use, another item dialog is open or the amount is not a number.</remarks>
	void submit(bool skill_in_use);

private:
	/// <summary>Returns the local display name for a typed NPC or player recipient.</summary>
	std::string target_display_name() const;
	/// <summary>True when the item was put on a person, an NPC or a dialog, not on the ground.</summary>
	bool has_target() const { return m_drop_x != 0; }
	/// <summary>True when an open dialog already handles an item.</summary>
	bool blocked_by_dialog() const;
	/// <summary>Reads the typed amount, at most the item's count. False when it is not a number.</summary>
	bool read_amount(uint64_t item_count, int& amount) const;
	void take_amount(int amount);
	void send_to_target(int amount);
	void drop_on_ground(int amount);
	/// <summary>Opens the NPC menu about the item in the given mode, at the mouse, and locks the slot for it.</summary>
	void open_npc_menu(int menu_mode, int target_x, int target_y, int amount);
	void offer_in_exchange(int amount);
	void put_on_sell_list(int amount);
	void deposit_in_bank(int amount);
	void send_give(int object_id, int amount);
};
