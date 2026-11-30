#include "dialog_text_content.h"
#include "game.h"
#include "game_constants.h"
#include "screen_on_game.h"

#include <cstddef>
#include <format>
#include <fstream>
#include <iterator>
#include <string>

namespace hb::client
{
	void load_text_dlg_contents(CGame* game, int type)
	{
		for (int i = 0; i < game_limits::max_text_dlg_lines; i++)
		{
			game->on_game()->m_msg_text_list[i].clear();
		}

		std::string fileName = std::format("contents/contents{}.txt", type);

		std::ifstream file(fileName);
		if (!file) return;

		std::string line;
		int index = 0;
		while (std::getline(file, line) && index < game_limits::max_text_dlg_lines)
		{
			if (!line.empty())
			{
				game->on_game()->m_msg_text_list[index] = line;
				index++;
			}
		}
	}

	int load_text_dlg_contents2(CGame* game, int type)
	{
		for (int i = 0; i < game_limits::max_text_dlg_lines; i++)
		{
			game->on_game()->m_msg_text_list2[i].clear();
		}

		std::string fileName = std::format("contents/contents{}.txt", type);

		std::ifstream file(fileName);
		if (!file) return -1;

		std::string line;
		int index = 0;
		while (std::getline(file, line) && index < game_limits::max_text_dlg_lines)
		{
			if (!line.empty())
			{
				game->on_game()->m_msg_text_list2[index] = line;
				index++;
			}
		}
		return index;
	}

	void load_game_msg_text_contents(CGame* game)
	{
		for (int i = 0; i < game_limits::max_game_msgs; i++)
		{
			game->m_game_msg_list[i].clear();
		}

		std::ifstream file("contents/gamemsglist.txt");
		if (!file) return;

		std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

		int index = 0;
		size_t start = 0;
		size_t end = 0;
		while ((end = content.find_first_of(";\n", start)) != std::string::npos && index < game_limits::max_game_msgs)
		{
			if (end > start)
			{
				std::string token = content.substr(start, end - start);
				game->m_game_msg_list[index] = token;
				index++;
			}
			start = end + 1;
		}
		if (start < content.size() && index < game_limits::max_game_msgs)
		{
			std::string token = content.substr(start);
			if (!token.empty())
			{
				game->m_game_msg_list[index] = token;
			}
		}
	}
}
