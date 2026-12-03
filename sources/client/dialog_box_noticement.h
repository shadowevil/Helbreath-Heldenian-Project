#pragma once

#include "dialog_box.h"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

class DialogBox_Noticement : public IDialogBox
{
public:
	explicit DialogBox_Noticement(CGame* game);

	void on_draw() override;
	bool on_click() override;

	/// <summary>Stores the shutdown keys and operator message received from the server.</summary>
	void set_shutdown_info(std::uint8_t mode, std::uint16_t seconds, std::string_view title_key,
		std::optional<std::int64_t> count, std::string_view default_body_key, std::string_view message);

	bool on_enable(int type, int64_t v1, int v2, std::string_view string) override;

private:
	std::uint8_t m_mode{};
	std::uint16_t m_countdown_seconds{};
	int m_param{};
	void draw_message(int x1, int x2, int y, int height);

	std::string m_custom_message;
	wrapped_lines m_rows;
	std::string m_title_key;
	std::optional<std::int64_t> m_title_count;
	std::string m_default_body_key;

	static constexpr ui_rect btn_ok{210, 128, 75, 19};
};
