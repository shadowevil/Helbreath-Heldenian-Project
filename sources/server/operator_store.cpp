#include "operator_store.h"

#include <cstdio>
#include <cstring>

#include "game.h"
#include "log.h"

using namespace hb::server::config;
using namespace hb::server::db;

namespace
{
    bool BeginTransaction(account_db* db)
    {
        return player_begin(db);
    }

    bool CommitTransaction(account_db* db)
    {
        return player_commit(db);
    }

    bool RollbackTransaction(account_db* db)
    {
        return player_rollback(db);
    }

    bool ClearTable(account_db* db, const char* tableName)
    {
        char sql[256] = {};
        std::snprintf(sql, sizeof(sql), "DELETE FROM %s;", tableName);
        return player_exec_logged(db, sql);
    }

    bool PrepareAndBindText(player_stmt& stmt, int idx, const char* value)
    {
        return stmt.bind_text(idx, value) == player_ok;
    }

}

bool SaveBannedListConfig(account_db* db, const CGame* game)
{
    if (db == nullptr || game == nullptr) {
        return false;
    }

    if (!BeginTransaction(db)) {
        return false;
    }

    if (!ClearTable(db, "banned_list")) {
        RollbackTransaction(db);
        return false;
    }

    auto stmt = db->prepare("INSERT INTO banned_list(ip_address) VALUES(?);");
    if (!stmt) {
        RollbackTransaction(db);
        return false;
    }

    for(int i = 0; i < MaxBanned; i++) {
        if (game->m_banned_list[i].banned_ip_address[0] == 0) {
            continue;
        }
        stmt->reset();
        if (!PrepareAndBindText(*stmt, 1, game->m_banned_list[i].banned_ip_address) ||
            stmt->step() != player_done) {
            stmt.reset();
            RollbackTransaction(db);
            return false;
        }
    }

    stmt.reset();
    if (!CommitTransaction(db)) {
        RollbackTransaction(db);
        return false;
    }
    return true;
}

bool LoadBannedListConfig(account_db* db, CGame* game)
{
    if (db == nullptr || game == nullptr) {
        return false;
    }

    for(int i = 0; i < MaxBanned; i++) {
        std::memset(game->m_banned_list[i].banned_ip_address, 0, sizeof(game->m_banned_list[i].banned_ip_address));
    }

    auto stmt = db->prepare("SELECT ip_address FROM banned_list ORDER BY ip_address;");
    if (!stmt) {
        return false;
    }

    int index = 0;
    while (stmt->step() == player_row) {
        if (index >= MaxBanned) {
            break;
        }
        player_copy_text(*stmt, 0, game->m_banned_list[index].banned_ip_address, sizeof(game->m_banned_list[index].banned_ip_address));
        index++;
    }

    stmt.reset();
    return true;
}

bool SaveAdminConfig(account_db* db, const CGame* game)
{
    if (db == nullptr || game == nullptr) {
        return false;
    }

    if (!BeginTransaction(db)) {
        return false;
    }

    if (!ClearTable(db, "admins")) {
        RollbackTransaction(db);
        return false;
    }

    auto stmt = db->prepare("INSERT INTO admins(account_name, character_name, approved_ip, admin_level) VALUES(?,?,?,?);");
    if (!stmt) {
        RollbackTransaction(db);
        return false;
    }

    for (int i = 0; i < game->m_admin_count; i++) {
        if (game->m_admin_list[i].m_account_name[0] == 0) {
            continue;
        }
        stmt->reset();
        if (!PrepareAndBindText(*stmt, 1, game->m_admin_list[i].m_account_name) ||
            !PrepareAndBindText(*stmt, 2, game->m_admin_list[i].m_char_name) ||
            !PrepareAndBindText(*stmt, 3, game->m_admin_list[i].approved_ip) ||
            stmt->bind_int(4, game->m_admin_list[i].m_admin_level) != player_ok ||
            stmt->step() != player_done) {
            stmt.reset();
            RollbackTransaction(db);
            return false;
        }
    }

    stmt.reset();
    if (!CommitTransaction(db)) {
        RollbackTransaction(db);
        return false;
    }
    return true;
}

bool LoadAdminConfig(account_db* db, CGame* game)
{
    if (db == nullptr || game == nullptr) {
        return false;
    }

    for (int i = 0; i < MaxAdmins; i++) {
        std::memset(&game->m_admin_list[i], 0, sizeof(AdminEntry));
    }
    game->m_admin_count = 0;

    auto stmt = db->prepare("SELECT account_name, character_name, approved_ip, admin_level FROM admins ORDER BY account_name;");
    if (!stmt) {
        return false;
    }

    int index = 0;
    while (stmt->step() == player_row) {
        if (index >= MaxAdmins) {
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

bool SaveCommandPermissions(account_db* db, const CGame* game)
{
    if (db == nullptr || game == nullptr) {
        return false;
    }

    if (!BeginTransaction(db)) {
        return false;
    }

    if (!ClearTable(db, "admin_command_permissions")) {
        RollbackTransaction(db);
        return false;
    }

    auto stmt = db->prepare("INSERT INTO admin_command_permissions(command, admin_level, description) VALUES(?,?,?);");
    if (!stmt) {
        RollbackTransaction(db);
        return false;
    }

    for (const auto& pair : game->m_command_permissions) {
        stmt->reset();
        const bool bound = stmt->bind_text(1, pair.first.c_str()) == player_ok
            && stmt->bind_int(2, pair.second.admin_level) == player_ok
            && stmt->bind_text(3, pair.second.description.c_str()) == player_ok;
        if (!bound || stmt->step() != player_done) {
            stmt.reset();
            RollbackTransaction(db);
            return false;
        }
    }

    stmt.reset();
    if (!CommitTransaction(db)) {
        RollbackTransaction(db);
        return false;
    }
    return true;
}

bool LoadCommandPermissions(account_db* db, CGame* game)
{
    if (db == nullptr || game == nullptr) {
        return false;
    }

    game->m_command_permissions.clear();

    auto stmt = db->prepare("SELECT command, admin_level, description FROM admin_command_permissions;");
    if (!stmt) {
        return false;
    }

    while (stmt->step() == player_row) {
        const char* name = reinterpret_cast<const char*>(stmt->column_text(0));
        int level = stmt->column_int(1);
        const char* desc = reinterpret_cast<const char*>(stmt->column_text(2));
        if (name != nullptr) {
            CommandPermission perm;
            perm.admin_level = level;
            perm.description = (desc != nullptr) ? desc : "";
            game->m_command_permissions[name] = perm;
        }
    }

    stmt.reset();
    return true;
}

bool AddBannedIp(account_db* db, const char* ip_address)
{
    if (db == nullptr || ip_address == nullptr || ip_address[0] == 0) {
        return false;
    }
    auto stmt = db->prepare("INSERT OR IGNORE INTO banned_list(ip_address) VALUES(?);");
    if (!stmt) {
        hb::logger::error("SQLite: banned IP insert prepare failed: {}", db->last_error());
        return false;
    }
    const bool ok = PrepareAndBindText(*stmt, 1, ip_address) && stmt->step() == player_done;
    if (!ok) {
        hb::logger::error("SQLite: banned IP insert failed: {}", db->last_error());
    }
    stmt.reset();
    return ok;
}
