#pragma once

#include "dialog_box.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

class DialogBox_Text : public IDialogBox
{
public:
	DialogBox_Text(CGame* game);
	~DialogBox_Text() override = default;

	void on_draw() override;
	bool on_click() override;
	PressResult on_press() override;

	bool on_enable(int type, int64_t v1, int v2, std::string_view string) override;

	/// <summary>Stores the latest server news for the Help menu.</summary>
	void set_news(std::string_view text);

	/// <summary>Identifies the current opening or content replacement of this dialog.</summary>
	std::uint64_t content_generation() const { return m_content_generation; }

	char m_mode{};
	short m_scroll_view{};

private:
	void draw_row(int x1, int x2, int y, std::string_view row);

	std::uint64_t m_content_generation = 0;
	std::optional<std::string> m_news;
	wrapped_lines m_rows;   // m_msg_text_list as drawn

	static constexpr ui_rect btn_close{155, 293, 73, 19};
	static constexpr ui_rect area_scroll{240, 40, 21, 281};
};
