#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <memory>

class CGame;

/// <summary>Base class for a slash command typed in chat.</summary>
class ChatCommand
{
public:
	virtual ~ChatCommand() = default;

	/// <summary>Returns the command name without the leading slash.</summary>
	virtual std::string_view get_name() const = 0;

	/// <summary>Runs the command.</summary>
	/// <param name="game">The game instance.</param>
	/// <param name="args">Text after the command name; may be empty.</param>
	/// <returns>True when the command handled the line.</returns>
	virtual bool execute(CGame* game, std::string_view args) = 0;
};

class ChatCommandManager
{
public:
	static ChatCommandManager& get();

	/// <summary>Stores the game pointer and registers the built-in commands.</summary>
	void initialize(CGame* game);

	/// <summary>Adds a command to the registry, which takes ownership.</summary>
	void register_command(std::unique_ptr<ChatCommand> command);

	/// <summary>Runs a chat line as a slash command; returns true when it named a registered command.</summary>
	/// <tags>slash command, dispatch</tags>
	bool process_command(std::string_view message);

private:
	ChatCommandManager() = default;
	~ChatCommandManager() = default;
	ChatCommandManager(const ChatCommandManager&) = delete;
	ChatCommandManager& operator=(const ChatCommandManager&) = delete;

	void register_built_in_commands();

	CGame* m_game = nullptr;

	std::vector<std::unique_ptr<ChatCommand>> m_commands;

	bool m_initialized = false;
};
