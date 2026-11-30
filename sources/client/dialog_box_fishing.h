#pragma once
#include "dialog_box.h"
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

	char m_mode{};
	std::string m_fish_name;
	int m_catch_chance{};
	int m_fish_count{};

private:
	static constexpr ui_rect btn_try_now{160, 70, 94, 21};
};
