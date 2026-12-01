#pragma once
#include "dialog_box.h"
#include <string_view>

class DialogBox_Manufacture : public IDialogBox
{
public:
	DialogBox_Manufacture(CGame* game);
	~DialogBox_Manufacture() override = default;

	void on_draw() override;
	bool on_click() override;
	PressResult on_press() override;
	bool on_item_drop() override;

	bool on_enable(int type, int64_t v1, int v2, std::string_view string) override;
	bool on_disable() override;
private:
	void draw_frame(short sX, short sY);
	/// <summary>Draws the alchemy and crafting bowl's frame art at (x, y) (shaken while creating) and clips the rest of
	/// on_draw to it.</summary>
	/// <tags>alchemy, crafting, frame, scissor</tags>
	void draw_bowl_frame(short sX, short sY);
	void draw_alchemy_waiting(short sX, short sY);
	void draw_alchemy_creating(short sX, short sY);
	void draw_manufacture_list(short sX, short sY);
	void draw_manufacture_waiting(short sX, short sY);
	void draw_manufacture_in_progress(short sX, short sY);
	void draw_manufacture_done(short sX, short sY);
	void add_crafting_result_hint();
	void draw_crafting_waiting(short sX, short sY);
	void draw_crafting_in_progress(short sX, short sY);
	void reset_item_slots();

	/// <summary>Goes back to the list when the recipe modes' selected display slot is empty or m_progress is out of range.</summary>
	/// <tags>recipe, mode</tags>
	/// <remarks>A recipe rebuild can clear the selected slot while the dialog is open (HH-0073).</remarks>
	void leave_recipe_mode_if_slot_empty();

	bool check_slot_item_click(int slotIndex, int itemIdx, int drawX, int drawY);

	/// <summary>Item drop helper: tries to add the item to the first empty slot; true on success.</summary>
	/// <tags>slot, drop</tags>
	bool try_add_item_to_slot(int item_id, bool updateBuildStatus);

	// Hit-test rects (dialog-relative, adj offsets baked in)
	static constexpr ui_rect btn_try_now{65, 183, 94, 21};          // alchemy + crafting "Try Now!"
	static constexpr ui_rect btn_back_mfg{31, 341, 64, 20};         // manufacture back
	static constexpr ui_rect btn_manufacture{159, 341, 96, 20};     // manufacture confirm

public:
	enum class mode : uint8_t
	{
		alchemy_waiting = 1,
		alchemy_creating = 2,
		manufacture_list = 3,
		manufacture_waiting = 4,
		manufacture_in_progress = 5,
		manufacture_done = 6,
		crafting_waiting = 7,
		crafting_in_progress = 8,
	};
	mode m_mode{mode::alchemy_waiting};
	short m_scroll_view{};
	int m_slot_1{-1};
	int m_slot_2{-1};
	int m_slot_3{-1};
	int m_slot_4{-1};
	int m_slot_5{-1};
	int m_slot_6{-1};
	uint32_t m_anim_timer{};
	int m_progress{};
	char m_anim_frame{};
	char m_result_flag{};
	int m_result_value{};    // the product's purity, or its completion - 100 (-100..100)
	char m_recipe_valid{};
	// manufacture_done: the built item's type, which picks the purity or completion line. Kept apart from the
	// slots, which hold inventory indices (HH-0073)
	int m_done_item_type{};
};
