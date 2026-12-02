#include "screenshot.h"
#include "game.h"
#include "event_list_manager.h"
#include "map_names.h"
#include "game_constants.h"
#include "game_fonts.h"
#include "lan_eng.h"
#include "localization.h"
#include "text_lib_ext.h"

#include <chrono>
#include <ctime>
#include <filesystem>
#include <format>
#include <string>

namespace hb::client
{
	void create_screen_shot(CGame* game)
	{
		game->m_screenshot_pending = true;
	}

	void save_screen_shot(CGame* game)
	{
		const std::string longMapName = hb::client::map_names::get_official_map(game, game->m_map_name).name;

		auto now = std::chrono::system_clock::now();
		auto time = std::chrono::system_clock::to_time_t(now);
		std::tm tm{};
#ifdef _WIN32
		localtime_s(&tm, &time);
#else
		localtime_r(&time, &tm);
#endif

		std::string timeStr = std::format("{:02d}:{:02d} - {:02d}:{:02d}:{:02d}",
			tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);

		auto stamp_time = [&timeStr]()
		{
			hb::shared::text::draw_text_aligned(GameFont::Default, 500, 30, 150, 15, timeStr.c_str(),
				hb::shared::text::TextStyle::from_color(GameColors::UIWhite),
				hb::shared::text::Align::TopCenter);
		};

		std::filesystem::create_directory("save");

		for (int i = 0; i < 1000; i++)
		{
			std::string fileName = std::format("save/helshot{:04d}{:02d}{:02d}_{:02d}{:02d}{:02d}_{}{:03d}.png",
				tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
				tm.tm_hour, tm.tm_min, tm.tm_sec,
				longMapName, i);

			if (!std::filesystem::exists(fileName))
			{
				game->m_Renderer->screenshot(fileName.c_str(), stamp_time);
				event_list_manager::get().add_event(hb::client::tr("notice.screenshot.saved", {{"file_path", std::format("{}", fileName)}}).c_str(), 10);
				return;
			}
		}
		event_list_manager::get().add_event(hb::client::tr("notice.screenshot.save_failed"), 10);
	}
} // namespace hb::client
