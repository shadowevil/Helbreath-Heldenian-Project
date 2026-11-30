#pragma once


#include "common_types.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <memory.h>
#include "game.h"

namespace hb::server::party
{
	// Party ids are 1 to MaxParty - 1 and index CGame::m_party_info
	constexpr int MaxParty = 2000;
	constexpr int MaxMemberEntries = 5000;
	constexpr int MaxPartyMember = 100;
}


class PartyManager
{
public:
	void set_server_change_status(char* name, int party_id);
	bool get_party_info(int gsch, char* name, int party_id);
	bool check_party_member(int gsch, int party_id, char* name);
	bool remove_member(int party_id, char* member_name);
	bool add_member(int party_id, char* member_name);
	bool delete_party(int party_id);
	int create_new_party_id(char* master_name);
	bool drop_member_entry(int party_id, const char* member_name);
	bool is_in_party(int client_h, int party_id, const char* name) const;
	void clear_party_slot(int party_id, int client_h);
	void release_join_request(int target_h);
	PartyManager(class CGame* game);
	virtual ~PartyManager();

	void join_party_handler(int client_h, int v1, const char * member_name);
	void request_create_party_handler(int client_h);
	void party_operation_result_handler(char *data);
	void party_operation_result_create(int client_h, char* name, int result, int party_id);
	void party_operation_result_join(int client_h, char* name, int result, int party_id);
	void party_operation_result_dismiss(int client_h, char* name, int result, int party_id);
	void party_operation_result_delete(int party_id);
	void party_operation_result_info(int client_h, char* name, int total, char* name_list);
	void request_delete_party_handler(int client_h);
	void request_accept_join_party_handler(int client_h, int result);
	void party_operation(char* data);

	int m_member_num_list[hb::server::party::MaxParty];

	struct {
		int m_party_id;
		char m_name[hb::shared::limits::CharNameLen];
		uint32_t server_change_time;
	} m_member_name_list[hb::server::party::MaxMemberEntries];

	class CGame* m_game;
};
