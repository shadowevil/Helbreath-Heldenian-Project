#pragma once

#include <string>
#include <vector>
#include <memory>

class CGame;
class CClient;

class ServerCommand
{
public:
	virtual ~ServerCommand() = default;
	virtual const char* get_name() const = 0;
	virtual const char* GetDescription() const = 0;
	virtual const char* GetHelp() const { return GetDescription(); }
	virtual void execute(CGame* game, const char* args) = 0;
};

class ServerCommandManager
{
public:
	static ServerCommandManager& get();

	void initialize(CGame* game);
	void register_command(std::unique_ptr<ServerCommand> command);
	/// <summary>Runs one console line: the first word names the command (matched case-insensitively), the rest is its arguments; returns false for an empty line or an unknown command.</summary>
	/// <tags>console</tags>
	bool process_command(const char* input);

private:
	ServerCommandManager() = default;
	~ServerCommandManager() = default;
	ServerCommandManager(const ServerCommandManager&) = delete;
	ServerCommandManager& operator=(const ServerCommandManager&) = delete;

	void register_built_in_commands();

	CGame* m_game = nullptr;
	std::vector<std::unique_ptr<ServerCommand>> m_commands;
	bool m_initialized = false;
};

namespace hb::server::admin
{

int find_admin_by_account(CGame& game, const char* account_name);

int find_admin_by_char_name(CGame& game, const char* charName);

bool is_client_admin(CGame& game, int client_h);

int get_command_required_level(const CGame& game, const char* cmdName);

/// <summary>Returns whether the player is a GM (GameMaster or above), GM mode on or off: such a viewer sees the
/// admin-invisible GMs in the /online list ("GM's should see other GM's").</summary>
/// <tags>admin level, admin invisible, online list</tags>
bool sees_invisible_gms(const CClient& client);

/// <summary>Returns whether the player is a GM (GameMaster or above) with GM mode on: such a viewer gets the GM detail
/// of the /online list (hover data, click to teleport).</summary>
/// <tags>gm mode, admin level, online list</tags>
bool is_gm_viewer(const CClient& client);

/// <summary>Returns whether the GM tag shows for the player: a GM with GM mode on who is not admin-invisible. The one rule
/// for the tag on /online entries and on chat lines.</summary>
/// <tags>gm mode, gm tag, admin invisible, chat, online list</tags>
bool gm_tag_visible(const CClient& client);

int find_client_by_name(const CGame& game, const char* name);

bool gm_teleport_to(CGame& game, int client_h, const char* dest_map, short dest_x, short dest_y);

} // namespace hb::server::admin
