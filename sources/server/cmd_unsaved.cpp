#include "cmd_unsaved.h"

#include "db/player_store.h"
#include "game.h"
#include "log.h"
#include "refusal_log.h"
#include "server_console.h"
#include "server_log_channels.h"
#include "unsaved_sessions.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace hb::server::unsaved
{
	/// <summary>The level and map of the character's stored row, for the list.</summary>
	static std::string stored_row_text(const std::string& character)
	{
		hb::server::db::player_db* db = hb::server::db::open_player_database();
		character_state state = {};
		if (db == nullptr || !load_character_state(db, character, state))
		{
			return "no stored row could be read";
		}
		return std::format("stored: level {} on {}", state.level, escape_log_text(state.map_name));
	}

	static std::string memory_text(const blocked_info& info)
	{
		if (!info.in_memory)
		{
			return "no data in memory";
		}
		return info.others.empty() ? "data in memory" : std::format("data of '{}' in memory", escape_log_text(info.parked_character));
	}

	/// <summary>After an accept: which further characters it let in with their old rows.</summary>
	static void print_accepted_others(const unsaved_sessions& sessions, const std::vector<blocked_info>& before)
	{
		for (const blocked_info& info : before)
		{
			if (!info.others.empty() && !sessions.is_blocked(info.block.account))
			{
				hb::console::info("'{}': that also accepts the old rows of {}.", typed_name(info.block.account), other_names(info));
			}
		}
	}

	static void warn_of_killed_stop(std::ptrdiff_t without_data)
	{
		if (without_data > 0)
		{
			hb::console::warn("After a stop that was killed, saved and old characters are mixed: accepting them all may leave items that were traded twice or not at all.");
		}
	}

	static std::ptrdiff_t count_without_data(const std::vector<blocked_info>& blocks)
	{
		return std::count_if(blocks.begin(), blocks.end(), [](const blocked_info& info) { return !info.in_memory; });
	}

	static void print_list(const unsaved_sessions& sessions)
	{
		const std::vector<blocked_info> blocks = sessions.list();
		for (const blocked_info& info : blocks)
		{
			const std::string others = other_names(info);
			hb::console::write("{} / {}: level {}, {}, {}, {}; {}{}", block_id(info.block),
				escape_log_text(info.block.character), info.block.level, block_kind_name(info.block.kind),
				memory_text(info), info.on_disk ? "block on disk" : "block NOT on disk",
				stored_row_text(info.block.character), others.empty() ? "" : std::format("; also unsaved: {}, accepted with it", others));
		}
		warn_of_killed_stop(count_without_data(blocks));
		hb::console::info("{} blocked account(s){}{}", blocks.size(), sessions.is_down() ? "; the player database is down" : "",
			sessions.has_unknown() ? "; the block file has unknown slots, nobody is admitted" : "");
	}

	static void accept_one(unsaved_sessions& sessions, const std::string& account)
	{
		const std::vector<blocked_info> blocks = sessions.list();
		if (sessions.accept_typed(account))
		{
			print_accepted_others(sessions, blocks);
			hb::console::success("Unblocked '{}' with its stored rows.", escape_log_text(account));
		}
		else
		{
			hb::console::error("No blocked account '{}'.", escape_log_text(account));
		}
	}

	static void accept_every(unsaved_sessions& sessions)
	{
		const std::vector<blocked_info> blocks = sessions.list();
		const std::ptrdiff_t count = count_without_data(blocks);
		if (!sessions.is_down())
		{
			warn_of_killed_stop(count);
			hb::console::info("{} of {} blocked account(s) have no data in memory.", count, blocks.size());
		}
		const std::optional<std::size_t> accepted = sessions.accept_all();
		if (!accepted)
		{
			hb::console::error("Refused: the player database is down.");
			return;
		}
		print_accepted_others(sessions, blocks);
		hb::console::success("Unblocked {} account(s) with their stored rows.", *accepted);
	}
} // namespace hb::server::unsaved

void CmdUnsaved::execute(CGame* game, const char* args)
{
	using namespace hb::server::unsaved;

	unsaved_sessions& sessions = *game->m_unsaved_sessions;
	std::istringstream stream(args != nullptr ? std::string(args) : std::string());
	std::vector<std::string> words;
	for (std::string word; stream >> word;)
	{
		words.push_back(word);
	}

	if (words.empty())
	{
		print_list(sessions);
		return;
	}
	hb::logger::log<hb::log_channel::security>("console: unsaved {}", hb::server::escape_log_text(args));
	if (words.size() == 3 && words[0] == "accept" && words[2] == "confirm")
	{
		// An account of the name "all" is still reachable: 'ALL' is the account, 'all' the keyword
		words[1] == "all" ? accept_every(sessions) : accept_one(sessions, words[1]);
	}
	else if (words.size() == 2 && words[0] == "discard-bad" && words[1] == "confirm")
	{
		if (sessions.discard_bad())
		{
			hb::console::success("The unknown slots are cleared.");
		}
		else
		{
			hb::console::error("{}", sessions.has_unknown() ? "Not done: the block file is gone, or cannot be read or written; the log says what to do." : "Nothing is unknown.");
		}
	}
	else
	{
		hb::console::error("{}", GetHelp());
	}
}
