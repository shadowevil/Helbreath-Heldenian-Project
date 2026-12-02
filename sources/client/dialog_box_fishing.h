#pragma once
#include "dialog_box.h"
#include <cstdint>
#include <string>
#include <string_view>

class DialogBox_Fishing : public IDialogBox
{
public:
	DialogBox_Fishing(CGame* game);
	~DialogBox_Fishing() override = default;

	void on_draw() override;
	bool on_click() override;
	bool on_enable(int type, int64_t v1, int v2, std::string_view string) override;
	bool on_disable() override;

	/// <summary>Captures the new fishing preview before the dialog opens.</summary>
	void set_preview(std::int16_t item_id, std::uint8_t made_plus);

	char m_mode{};
	int m_catch_chance{};
	int m_fish_count{};

private:
	static constexpr ui_rect btn_try_now{160, 70, 94, 21};
	std::int16_t m_fish_item_id{};
	std::string m_fish_name;
};
