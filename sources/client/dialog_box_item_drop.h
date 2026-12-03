#pragma once
#include "dialog_box.h"
#include "item_slot_ref.h"
#include <string>
#include <string_view>

class DialogBox_ItemDrop : public IDialogBox
{
public:
	DialogBox_ItemDrop(CGame* game);
	~DialogBox_ItemDrop() override = default;

	void on_update() override;
	void on_draw() override;
	bool on_click() override;
	bool on_enable(int type, int64_t v1, int v2, std::string_view string) override;
	bool on_disable() override;

	char m_mode{};
	short m_item_index{};
	std::string m_name;

private:
	hb::client::item_slot_ref m_item;

	static constexpr ui_rect btn_yes{30, 55, 75, 21};
	static constexpr ui_rect btn_no{170, 55, 75, 21};
	static constexpr ui_rect link_toggle{35, 80, 206, 11};
};
