#include "operator_store.h"

#include <cstring>
#include <string>
#include <string_view>

#include "game.h"
#include "log.h"

using namespace hb::server::config;
using namespace hb::server::db;

namespace hb::server::operator_store
{
	/// <summary>Starts a save: opens a transaction and empties the table, or returns false with nothing left open.</summary>
	/// <remarks>The table name is spliced into the SQL: pass only a fixed internal table name, never caller or player input.</remarks>
	bool begin_replace(hb::server::db::player_db* db, std::string_view table)
	{
		if (!player_begin(db))
		{
			return false;
		}
		if (!player_exec_logged(db, ("DELETE FROM " + std::string(table) + ";").c_str()))
		{
			player_rollback(db);
			return false;
		}
		return true;
	}

	bool bind_text(player_stmt& stmt, int index, const char* value)
	{
		return stmt.bind_text(index, value) == player_ok;
	}
} // namespace hb::server::operator_store

bool load_banned_list_config(hb::server::db::player_db* db, CGame* game)
{
	if (db == nullptr || game == nullptr)
	{
		return false;
	}

	for (int i = 0; i < MaxBanned; i++)
	{
		std::memset(game->m_banned_list[i].banned_ip_address, 0, sizeof(game->m_banned_list[i].banned_ip_address));
	}

	auto stmt = db->prepare("SELECT ip_address FROM banned_list ORDER BY ip_address;");
	if (!stmt)
	{
		return false;
	}

	int index = 0;
	while (stmt->step() == player_row)
	{
		if (index >= MaxBanned)
		{
			break;
		}
		player_copy_text(*stmt, 0, game->m_banned_list[index].banned_ip_address, sizeof(game->m_banned_list[index].banned_ip_address));
		index++;
	}

	stmt.reset();
	return true;
}

bool save_admin_config(hb::server::db::player_db* db, const CGame* game)
{
	if (db == nullptr || game == nullptr)
	{
		return false;
	}

	if (!hb::server::operator_store::begin_replace(db, "admins"))
	{
		return false;
	}

	auto stmt = db->prepare("INSERT INTO admins(account_name, character_name, approved_ip, admin_level) VALUES(?,?,?,?);");
	if (!stmt)
	{
		player_rollback(db);
		return false;
	}

	for (int i = 0; i < game->m_admin_count; i++)
	{
		if (game->m_admin_list[i].m_account_name[0] == 0)
		{
			continue;
		}
		stmt->reset();
		if (!hb::server::operator_store::bind_text(*stmt, 1, game->m_admin_list[i].m_account_name) ||
			!hb::server::operator_store::bind_text(*stmt, 2, game->m_admin_list[i].m_char_name) ||
			!hb::server::operator_store::bind_text(*stmt, 3, game->m_admin_list[i].approved_ip) ||
			stmt->bind_int(4, game->m_admin_list[i].m_admin_level) != player_ok ||
			stmt->step() != player_done)
		{
			stmt.reset();
			player_rollback(db);
			return false;
		}
	}

	stmt.reset();
	// Schemata's commit() rolls a refused COMMIT back before it throws, so a failure leaves no transaction open.
	return player_commit(db);
}

bool load_admin_config(hb::server::db::player_db* db, CGame* game)
{
	if (db == nullptr || game == nullptr)
	{
		return false;
	}

	for (int i = 0; i < MaxAdmins; i++)
	{
		std::memset(&game->m_admin_list[i], 0, sizeof(AdminEntry));
	}
	game->m_admin_count = 0;

	auto stmt = db->prepare("SELECT account_name, character_name, approved_ip, admin_level FROM admins ORDER BY account_name;");
	if (!stmt)
	{
		return false;
	}

	int index = 0;
	while (stmt->step() == player_row)
	{
		if (index >= MaxAdmins)
		{
			break;
		}
		player_copy_text(*stmt, 0, game->m_admin_list[index].m_account_name, sizeof(game->m_admin_list[index].m_account_name));
		player_copy_text(*stmt, 1, game->m_admin_list[index].m_char_name, sizeof(game->m_admin_list[index].m_char_name));
		player_copy_text(*stmt, 2, game->m_admin_list[index].approved_ip, sizeof(game->m_admin_list[index].approved_ip));
		game->m_admin_list[index].m_admin_level = stmt->column_int(3);
		if (game->m_admin_list[index].m_admin_level < 1)
			game->m_admin_list[index].m_admin_level = 1;
		index++;
	}

	stmt.reset();
	game->m_admin_count = index;
	return true;
}

bool save_command_permissions(hb::server::db::player_db* db, const CGame* game)
{
	if (db == nullptr || game == nullptr)
	{
		return false;
	}

	if (!hb::server::operator_store::begin_replace(db, "admin_command_permissions"))
	{
		return false;
	}

	auto stmt = db->prepare("INSERT INTO admin_command_permissions(command, admin_level, description) VALUES(?,?,?);");
	if (!stmt)
	{
		player_rollback(db);
		return false;
	}

	for (const auto& pair : game->m_command_permissions)
	{
		stmt->reset();
		const bool bound = stmt->bind_text(1, pair.first.c_str()) == player_ok
			&& stmt->bind_int(2, pair.second.admin_level) == player_ok
			&& stmt->bind_text(3, pair.second.description.c_str()) == player_ok;
		if (!bound || stmt->step() != player_done)
		{
			stmt.reset();
			player_rollback(db);
			return false;
		}
	}

	stmt.reset();
	// Schemata's commit() rolls a refused COMMIT back before it throws, so a failure leaves no transaction open.
	return player_commit(db);
}

bool load_command_permissions(hb::server::db::player_db* db, CGame* game)
{
	if (db == nullptr || game == nullptr)
	{
		return false;
	}

	game->m_command_permissions.clear();

	auto stmt = db->prepare("SELECT command, admin_level, description FROM admin_command_permissions;");
	if (!stmt)
	{
		return false;
	}

	while (stmt->step() == player_row)
	{
		const char* name = reinterpret_cast<const char*>(stmt->column_text(0));
		int level = stmt->column_int(1);
		const char* desc = reinterpret_cast<const char*>(stmt->column_text(2));
		if (name != nullptr)
		{
			CommandPermission perm;
			perm.admin_level = level;
			perm.description = (desc != nullptr) ? desc : "";
			game->m_command_permissions[name] = perm;
		}
	}

	stmt.reset();
	return true;
}

bool add_banned_ip(hb::server::db::player_db* db, const char* ip_address)
{
	if (db == nullptr || ip_address == nullptr || ip_address[0] == 0)
	{
		return false;
	}
	auto stmt = db->prepare("INSERT OR IGNORE INTO banned_list(ip_address) VALUES(?);");
	if (!stmt)
	{
		hb::logger::error("SQLite: banned IP insert prepare failed: {}", db->last_error());
		return false;
	}
	const bool ok = hb::server::operator_store::bind_text(*stmt, 1, ip_address) && stmt->step() == player_done;
	if (!ok)
	{
		hb::logger::error("SQLite: banned IP insert failed: {}", db->last_error());
	}
	stmt.reset();
	return ok;
}
