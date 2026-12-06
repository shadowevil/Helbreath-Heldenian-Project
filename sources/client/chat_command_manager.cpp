#include "chat_command_manager.h"
#include "dialog_box_manager.h"
#include "dialog_box_online_list.h"
#include "event_list_manager.h"
#include "game.h"
#include "lan_eng.h"
#include "localization.h"
#include "net_constants.h"
#include "player.h"
#include <algorithm>
#include <cstddef>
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
		std::string_view get_name() const override { return "tooff"; }

		bool execute(CGame* game, std::string_view args) override
		{
			const std::string_view name = first_word(args);
			if (name.empty()) return true;

			if (name.length() > max_refused_name_length)
			{
				event_list_manager::get().add_event(hb::client::tr("chat.refuse.name_too_long"), 10);
			}
			else if (std::string_view(game->m_player->m_player_name).substr(0, max_refused_name_length) == name)
			{
				event_list_manager::get().add_event(hb::client::tr("chat.refuse.self_target"), 10);
			}
			else
			{
				game->m_ex_id = name;
				const std::string text = hb::client::tr("chat.refuse.character_added", {{"character_name", std::format("{}", name)}});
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
		std::string_view get_name() const override { return "toon"; }

		bool execute(CGame* game, std::string_view args) override
		{
			const std::string_view name = first_word(args);
			if (name.empty()) return true;

			if (name.length() > max_refused_name_length)
			{
				event_list_manager::get().add_event(hb::client::tr("chat.refuse.name_too_long"), 10);
			}
			else if (game->m_ex_id == name)
			{
				game->m_ex_id.clear();
				const std::string text = hb::client::tr("chat.refuse.character_removed", {{"character_name", std::format("{}", name)}});
				event_list_manager::get().add_event(text.c_str(), 10);
			}
			return true;
		}
	};

	/// <summary>/online: reopens the online list from the client's cached copy while it is younger than the server's
	/// cooldown, sending nothing; otherwise the line goes to the server (a stale cached list is shown meanwhile).</summary>
	/// <tags>chat, online list, cache</tags>
	/// <remarks>The open dialog's quiet refresh comes through here too, always past the cooldown, so it is sent.</remarks>
	class online_list_command : public ChatCommand
	{
	public:
		std::string_view get_name() const override { return "online"; }

		bool execute(CGame* game, std::string_view args) override
		{
			auto* dialog = game->get_dialog_box_manager().get_dialog_as<DialogBox_OnlineList>(DialogBoxId::OnlineList);
			return dialog != nullptr && dialog->show_cached();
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
bool ChatCommandManager::process_command(std::string_view message)
{
	if (m_game == nullptr || !message.starts_with('/'))
		return false;

	const std::string_view command = message.substr(1);

	for (const auto& cmd : m_commands)
	{
		const std::string_view name = cmd->get_name();

		if (command.starts_with(name))
		{
			std::string_view args = command.substr(name.size());
			if (args.empty() || args.front() == ' ' || args.front() == '\t')
			{
				args.remove_prefix(std::min(args.find_first_not_of(" \t"), args.size()));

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
	register_command(std::make_unique<hb::client::chat_commands::online_list_command>());
}
