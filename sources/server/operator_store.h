#pragma once

#include "db/player_store.h"

class CGame;

// The operator tables in player.db (d-044, HH-0146): the banned IPs, the admins and the command levels. Until
// HH-0146 they were in the generated gamedata.db. Every function is given hb::server::db::open_player_database().
// Each Save replaces its table in one transaction.
bool load_banned_list_config(hb::server::db::player_db* db, CGame* game);
bool save_admin_config(hb::server::db::player_db* db, const CGame* game);
bool load_admin_config(hb::server::db::player_db* db, CGame* game);
bool save_command_permissions(hb::server::db::player_db* db, const CGame* game);
bool load_command_permissions(hb::server::db::player_db* db, CGame* game);
