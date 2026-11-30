#include "chat_command_manager.h"
#include "event_list_manager.h"
#include "game.h"
#include "lan_eng.h"
#include "net_constants.h"
#include "player.h"
#include <cstddef>
#include <cstring>
#include <format>
#include <memory>
#include <string>
#include <string_view>

namespace hb::client::chat_commands
{
	/// <summary>The longest character name that /tooff and /toon take.</summary>
	inline constexpr std::size_t max_refused_name_length = hb::shared::limits::CharNameLen - 1;

	/// <summary>Returns the first word of a command's arguments, empty when there is none.</summary>
	static std::string_view first_word(std::string_view text)
	{
		constexpr std::string_view separators = " \t\n";
		const std::size_t begin = text.find_first_not_of(separators);
		if (begin == std::string_view::npos) return {};
		return text.substr(begin, text.find_first_of(separators, begin) - begin);
	}

	/// <summary>/tooff name: refuses every chat message of one sender until /toon or the client closes.</summary>
	/// <tags>chat, refuse, ignore, tooff</tags>
	/// <remarks>As in 2.20 one sender is held: a second /tooff replaces the first. The line is never sent to the server.</remarks>
	class refuse_sender_command : public ChatCommand
	{
	public:
		const char* get_name() const override { return "tooff"; }

		bool execute(CGame* game, const char* args) override
		{
			const std::string_view name = first_word(args != nullptr ? std::string_view(args) : std::string_view());
			if (name.empty()) return true;

			if (name.length() > max_refused_name_length)
			{
				event_list_manager::get().add_event(BCHECK_LOCAL_CHAT_COMMAND5, 10);
			}
			else if (std::string_view(game->m_player->m_player_name).substr(0, max_refused_name_length) == name)
			{
				event_list_manager::get().add_event(BCHECK_LOCAL_CHAT_COMMAND2, 10);
			}
			else
			{
				game->m_ex_id = name;
				const std::string text = std::format(BCHECK_LOCAL_CHAT_COMMAND3, name);
				event_list_manager::get().add_event(text.c_str(), 10);
			}
			return true;
		}
	};

	/// <summary>/toon name: accepts the refused sender's messages again when the name is the refused one.</summary>
	/// <tags>chat, refuse, ignore, toon</tags>
	/// <remarks>As in 2.20 the name is case sensitive and any other name is ignored without a message. The line is never sent to the server.</remarks>
	class accept_sender_command : public ChatCommand
	{
	public:
		const char* get_name() const override { return "toon"; }

		bool execute(CGame* game, const char* args) override
		{
			const std::string_view name = first_word(args != nullptr ? std::string_view(args) : std::string_view());
			if (name.empty()) return true;

			if (name.length() > max_refused_name_length)
			{
				event_list_manager::get().add_event(BCHECK_LOCAL_CHAT_COMMAND5, 10);
			}
			else if (game->m_ex_id == name)
			{
				game->m_ex_id.clear();
				const std::string text = std::format(BCHECK_LOCAL_CHAT_COMMAND1, name);
				event_list_manager::get().add_event(text.c_str(), 10);
			}
			return true;
		}
	};
}

ChatCommandManager& ChatCommandManager::get()
{
	static ChatCommandManager instance;
	return instance;
}

void ChatCommandManager::initialize(CGame* game)
{
	if (m_initialized)
		return;

	m_game = game;
	register_built_in_commands();
	m_initialized = true;
}

void ChatCommandManager::register_command(std::unique_ptr<ChatCommand> command)
{
	m_commands.push_back(std::move(command));
}

/// <summary>Runs the registered command named by a "/command args" chat line.</summary>
/// <tags>slash command, dispatch</tags>
/// <remarks>The name must be followed by a space, tab or the end of the line, so "/foo" does not match "/foobar".
/// The arguments passed on skip the whitespace after the name.</remarks>
bool ChatCommandManager::process_command(const char* message)
{
	if (m_game == nullptr || message == nullptr)
		return false;

	if (message[0] != '/')
		return false;

	const char* command = message + 1;

	for (const auto& cmd : m_commands)
	{
		const char* cmdName = cmd->get_name();
		size_t cmdLen = std::strlen(cmdName);

		if (std::strncmp(command, cmdName, cmdLen) == 0)
		{
			char nextChar = command[cmdLen];
			if (nextChar == '\0' || nextChar == ' ' || nextChar == '\t')
			{
				const char* args = command + cmdLen;
				while (*args == ' ' || *args == '\t')
					args++;

				return cmd->execute(m_game, args);
			}
		}
	}

	return false;
}

void ChatCommandManager::register_built_in_commands()
{
	register_command(std::make_unique<hb::client::chat_commands::refuse_sender_command>());
	register_command(std::make_unique<hb::client::chat_commands::accept_sender_command>());
}
