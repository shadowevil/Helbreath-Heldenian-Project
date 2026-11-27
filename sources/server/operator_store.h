#pragma once

#include "account_sqlite_store.h"

class CGame;

// The operator tables in player.db (d-044, HH-0146): the banned IPs, the admins and the command levels. Until
// HH-0146 they were in the generated gamedata.db. Every function is given hb::server::db::open_player_database().
// Each Save replaces its table in one transaction.
bool SaveBannedListConfig(account_db* db, const CGame* game);
bool LoadBannedListConfig(account_db* db, CGame* game);
bool SaveAdminConfig(account_db* db, const CGame* game);
bool LoadAdminConfig(account_db* db, CGame* game);
bool SaveCommandPermissions(account_db* db, const CGame* game);
bool LoadCommandPermissions(account_db* db, CGame* game);

// Adds one IP to banned_list (an automatic ban; gameconfigs/bannedlist.cfg before HH-0146). True when it is there
// afterwards, also when it already was.
bool AddBannedIp(account_db* db, const char* ip_address);
