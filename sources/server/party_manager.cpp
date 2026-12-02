#include "common_types.h"
#include "forced_logout.h"
#include "party_manager.h"
#include "packet/shared_packets.h"
#include "db/text_copy.h"
#include "notify_sender.h"
#include "wire_text.h"
#include "log.h"
#include "string_compat.h"
#include <string_view>

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;

// party_manager.h is read before game.h defines MaxClients, so the two are compared here
static_assert(hb::server::party::MaxParty == MaxClients, "m_party_info has one slot per party id");

PartyManager::PartyManager(class CGame* game)
{
	

	for(int i = 0; i < hb::server::party::MaxParty; i++) {
		m_member_num_list[i] = 0;
	}

	for(int i = 0; i < hb::server::party::MaxMemberEntries; i++) {
		m_member_name_list[i].m_party_id = 0;
		m_member_name_list[i].server_change_time = 0;
		std::memset(m_member_name_list[i].m_name, 0, sizeof(m_member_name_list[i].m_name));
	}

	m_game = game;
}

PartyManager::~PartyManager()
{

}

int PartyManager::create_new_party_id(char* master_name)
{
	int party_id;

	for(int i = 1; i < hb::server::party::MaxMemberEntries; i++)
		if ((m_member_name_list[i].m_party_id != 0) && (hb_stricmp(m_member_name_list[i].m_name, master_name) == 0)) return 0;

	party_id = 0;
	for(int i = 1; i < hb::server::party::MaxParty; i++)
		if (m_member_num_list[i] == 0) {
			party_id = i;
			m_member_num_list[party_id]++;
			break;
		}

	if (party_id == 0) return 0;
	for(int i = 1; i < hb::server::party::MaxMemberEntries; i++)
		if (m_member_name_list[i].m_party_id == 0) {
			m_member_name_list[i].m_party_id = party_id;
			hb::server::db::copy_text(m_member_name_list[i].m_name, master_name);

			hb::logger::log("New party(ID:{} Master:{})", party_id, master_name);

			return party_id;
		}

	m_member_num_list[party_id]--;
	return 0;
}

/// <summary>Removes the member's list entry and its count, without deleting a party left with one member.</summary>
bool PartyManager::drop_member_entry(int party_id, const char* member_name)
{
	for(int i = 1; i < hb::server::party::MaxMemberEntries; i++)
		if ((m_member_name_list[i].m_party_id == party_id) && (hb_stricmp(m_member_name_list[i].m_name, member_name) == 0)) {
			m_member_name_list[i].m_party_id = 0;
			m_member_name_list[i].server_change_time = 0;
			std::memset(m_member_name_list[i].m_name, 0, sizeof(m_member_name_list[i].m_name));
			m_member_num_list[party_id]--;
			return true;
		}

	return false;
}

/// <summary>True when the client is the named player and a confirmed member of the party.</summary>
bool PartyManager::is_in_party(int client_h, int party_id, const char* name) const
{
	if ((client_h < 1) || (client_h >= MaxClients) || (m_game->m_client_list[client_h] == 0)) return false;
	const CClient& client = *m_game->m_client_list[client_h];
	return (client.m_party_id == party_id) && (client.m_party_status == PartyStatus::Confirm) && (hb_stricmp(client.m_char_name, name) == 0);
}

/// <summary>Takes the client's slot out of the party table and closes the gap, so the first total_members slots stay filled.</summary>
void PartyManager::clear_party_slot(int party_id, int client_h)
{
	if ((party_id < 1) || (party_id >= hb::server::party::MaxParty)) return;

	auto& party = m_game->m_party_info[party_id];
	for (int i = 0; i < hb::shared::limits::MaxPartyMembers; i++)
		if (party.index[i] == client_h) {
			party.index[i] = 0;
			party.total_members--;
			hb::logger::log("Party {}: member {} out, total={}", party_id, client_h, party.total_members);
			break;
		}

	for (int i = 0; i < hb::shared::limits::MaxPartyMembers - 1; i++)
		if ((party.index[i] == 0) && (party.index[i + 1] != 0)) {
			party.index[i] = party.index[i + 1];
			party.index[i + 1] = 0;
		}
}

/// <summary>Ends the join request waiting on this client's answer: the requester is refused and leaves Processing.</summary>
/// <remarks>For a client who can no longer answer it. 2.20 leaves the requester waiting until he withdraws.</remarks>
void PartyManager::release_join_request(int target_h)
{
	CClient& target = *m_game->m_client_list[target_h];
	const int requester_h = target.m_req_join_party_client_h;
	if ((requester_h > 0) && (requester_h < MaxClients) && (requester_h != target_h) && (m_game->m_client_list[requester_h] != 0)) {
		CClient& requester = *m_game->m_client_list[requester_h];
		if ((requester.m_party_status == PartyStatus::Processing) && (requester.m_party_id == 0) && (requester.m_req_join_party_client_h == target_h) &&
			(hb_stricmp(requester.m_req_join_party_name, target.m_char_name) == 0)) {
			requester.m_party_status = PartyStatus::Null;
			requester.m_req_join_party_client_h = 0;
			std::memset(requester.m_req_join_party_name, 0, sizeof(requester.m_req_join_party_name));
			m_game->send_notify_msg(0, requester_h, Notify::Party, 7, 0, 0, 0);
		}
	}

	target.m_req_join_party_client_h = 0;
	std::memset(target.m_req_join_party_name, 0, sizeof(target.m_req_join_party_name));
}

bool PartyManager::delete_party(int party_id)
{
	bool flag;
	char data[120];

	flag = false;
	m_member_num_list[party_id] = 0;

	for(int i = 1; i < hb::server::party::MaxMemberEntries; i++)
		if (m_member_name_list[i].m_party_id == party_id) {
			m_member_name_list[i].m_party_id = 0;
			m_member_name_list[i].server_change_time = 0;
			std::memset(m_member_name_list[i].m_name, 0, sizeof(m_member_name_list[i].m_name));
			flag = true;
		}

	std::memset(data, 0, sizeof(data));
	hb::net::PartyOpResultDelete delResult{};
	delResult.op_type = 2;
	delResult.party_id = static_cast<uint16_t>(party_id);
	std::memcpy(data, &delResult, sizeof(delResult));
	party_operation_result_handler(data);

	hb::logger::log("Delete party(ID:{})", party_id);

	return flag;
}

bool PartyManager::add_member(int party_id, char* member_name)
{
	

	if ((party_id < 1) || (party_id >= hb::server::party::MaxParty)) return false;
	if (m_member_num_list[party_id] >= hb::shared::limits::MaxPartyMembers) return false;

	for(int i = 1; i < hb::server::party::MaxMemberEntries; i++)
		if ((m_member_name_list[i].m_party_id != 0) && (hb_stricmp(m_member_name_list[i].m_name, member_name) == 0))
		{
			// The count that drops is the old party's; the joined party is never the one deleted
			const int old_party_id = m_member_name_list[i].m_party_id;
			m_member_name_list[i].m_party_id = 0;
			m_member_name_list[i].server_change_time = 0;
			std::memset(m_member_name_list[i].m_name, 0, sizeof(m_member_name_list[i].m_name));

			for (int member_h = 1; member_h < MaxClients; member_h++)
				if ((m_game->m_client_list[member_h] != 0) && (hb_stricmp(m_game->m_client_list[member_h]->m_char_name, member_name) == 0)) {
					CClient& member = *m_game->m_client_list[member_h];
					clear_party_slot(old_party_id, member_h);
					if (member.m_party_id == old_party_id) {
						member.m_party_id = 0;
						if (member.m_party_status == PartyStatus::Confirm) member.m_party_status = PartyStatus::Null;
					}
				}

			m_member_num_list[old_party_id]--;
			if ((old_party_id != party_id) && (m_member_num_list[old_party_id] <= 1)) delete_party(old_party_id);
		}

	for(int i = 1; i < hb::server::party::MaxMemberEntries; i++)
		if (m_member_name_list[i].m_party_id == 0) {
			m_member_name_list[i].m_party_id = party_id;
			m_member_name_list[i].server_change_time = 0;
			hb::server::db::copy_text(m_member_name_list[i].m_name, member_name);
			m_member_num_list[party_id]++;

			hb::logger::log("Add Member: PartyID:{} Name:{}", party_id, member_name);
			return true;
		}

	return false;
}

bool PartyManager::remove_member(int party_id, char* member_name)
{
	

	for(int i = 1; i < hb::server::party::MaxMemberEntries; i++)
		if ((m_member_name_list[i].m_party_id == party_id) && (hb_stricmp(m_member_name_list[i].m_name, member_name) == 0)) {

			m_member_name_list[i].m_party_id = 0;
			m_member_name_list[i].server_change_time = 0;
			std::memset(m_member_name_list[i].m_name, 0, sizeof(m_member_name_list[i].m_name));

			m_member_num_list[party_id]--;
			if (m_member_num_list[party_id] <= 1) delete_party(party_id);

			hb::logger::log("Remove Member: PartyID:{} Name:{}", party_id, member_name);
			return true;
		}

	return false;
}

bool PartyManager::check_party_member(int gsch, int party_id, char* name)
{
	char data[120]{};

	for (int i = 1; i < hb::server::party::MaxMemberEntries; i++)
		if ((m_member_name_list[i].m_party_id == party_id) && (hb_stricmp(m_member_name_list[i].m_name, name) == 0)) {
			m_member_name_list[i].server_change_time = 0;
			return true;
		}

	hb::net::PartyOpCreateRequest req{};
	req.op_type = 3;
	req.client_h = static_cast<uint16_t>(gsch);
	hb::server::db::copy_text(req.name, name);
	std::memcpy(data, &req, sizeof(req));
	party_operation_result_handler(data);

	return false;
}

bool PartyManager::get_party_info(int gsch, char* name, int party_id)
{
	char data[1024]{};

	auto& hdr = *reinterpret_cast<hb::net::PartyOpResultInfoHeader*>(data);
	hdr.op_type = 5;
	hdr.client_h = static_cast<uint16_t>(gsch);
	hb::server::db::copy_text(hdr.name, name);

	char* cp = data + sizeof(hb::net::PartyOpResultInfoHeader);
	int total = 0;
	for (int i = 1; i < hb::server::party::MaxMemberEntries; i++)
		if ((m_member_name_list[i].m_party_id == party_id) && (m_member_name_list[i].m_party_id != 0)) {
			// No more names than the buffer holds
			if (cp + hb::shared::limits::CharNameLen > data + sizeof(data)) break;
			hb::server::wire_text(m_member_name_list[i].m_name).copy(cp, hb::shared::limits::CharNameLen - 1);
			cp += hb::shared::limits::CharNameLen;
			total++;
		}

	hdr.total = static_cast<uint16_t>(total);
	party_operation_result_handler(data);

	return true;
}

void PartyManager::set_server_change_status(char* name, int party_id)
{
	

	for(int i = 1; i < hb::server::party::MaxMemberEntries; i++)
		if ((m_member_name_list[i].m_party_id == party_id) && (hb_stricmp(m_member_name_list[i].m_name, name) == 0)) {
			m_member_name_list[i].server_change_time = GameClock::GetTimeMS();
			return;
		}
}

void PartyManager::join_party_handler(int client_h, int v1, const char* member_name)
{
	char data[120]{};

	if (m_game->m_client_list[client_h] == 0) return;

	switch (v1) {
	case 0:
		// RequestPartyLeave: leave the party, or withdraw a join request still pending (once RequestAcceptJoinParty 2)
		if (m_game->m_client_list[client_h]->m_party_id != 0) {
			request_delete_party_handler(client_h);
		}
		else {
			const int iH = m_game->m_client_list[client_h]->m_req_join_party_client_h;
			release_join_request(client_h);
			if ((m_game->m_client_list[iH] != 0) && (m_game->m_client_list[iH]->m_req_join_party_client_h == client_h) &&
				(hb_stricmp(m_game->m_client_list[iH]->m_req_join_party_name, m_game->m_client_list[client_h]->m_char_name) == 0)) {
				m_game->m_client_list[iH]->m_req_join_party_client_h = 0;
				std::memset(m_game->m_client_list[iH]->m_req_join_party_name, 0, sizeof(m_game->m_client_list[iH]->m_req_join_party_name));
			}

			m_game->m_client_list[client_h]->m_party_status = PartyStatus::Null;
		}
		break;

	case 1:
		hb::logger::log("Party join request: player={}({}) party={} status={} target={} name={}", m_game->m_client_list[client_h]->m_char_name, client_h, m_game->m_client_list[client_h]->m_party_id, m_game->m_client_list[client_h]->m_party_status, m_game->m_client_list[client_h]->m_req_join_party_client_h, m_game->m_client_list[client_h]->m_req_join_party_name);

		// A member keeps his party (2.20, v2.19: the resets below are commented out)
		if (m_game->m_client_list[client_h]->m_party_id != 0) {
			// Event 7 replaces his invitation, so whoever waited on him can no longer be answered; his party stays
			release_join_request(client_h);
			m_game->send_notify_msg(0, client_h, Notify::Party, 7, 0, 0, 0);
			hb::logger::log("Party join rejected (already in a party)");
			return;
		}

		// A request still pending: it ends here, and the next one starts clean
		if (m_game->m_client_list[client_h]->m_party_status != PartyStatus::Null) {
			m_game->send_notify_msg(0, client_h, Notify::Party, 7, 0, 0, 0);
			m_game->m_client_list[client_h]->m_req_join_party_client_h = 0;
			std::memset(m_game->m_client_list[client_h]->m_req_join_party_name, 0, sizeof(m_game->m_client_list[client_h]->m_req_join_party_name));
			m_game->m_client_list[client_h]->m_party_status = PartyStatus::Null;
			hb::logger::log("Party join rejected (reason 1)");
			return;
		}

		for(int i = 1; i < MaxClients; i++)
			if ((m_game->m_client_list[i] != 0) && (hb_stricmp(m_game->m_client_list[i]->m_char_name, member_name) == 0)) {
				if (m_game->m_client_list[i]->m_appearance.is_walking || hb::server::forced_logout::is_untouchable(*m_game, *m_game->m_client_list[i])) {
					release_join_request(client_h);
					m_game->send_notify_msg(0, client_h, Notify::Party, 7, 0, 0, 0);
					hb::logger::log("Party join rejected (reason 2)");
				}
				else if (m_game->m_client_list[i]->m_side != m_game->m_client_list[client_h]->m_side) {
					release_join_request(client_h);
					m_game->send_notify_msg(0, client_h, Notify::Party, 7, 0, 0, 0);
					hb::logger::log("Party join rejected (reason 3)");
				}
				else if (m_game->m_client_list[i]->m_party_status == PartyStatus::Processing) {
					m_game->send_notify_msg(0, client_h, Notify::Party, 7, 0, 0, 0);
					hb::logger::log("Party join rejected (reason 4)");
					hb::logger::log("Party join rejected: client={} party={} name={}", i, m_game->m_client_list[i]->m_party_id, m_game->m_client_list[i]->m_req_join_party_name);

					release_join_request(client_h);
					m_game->m_client_list[client_h]->m_party_status = PartyStatus::Null;
				}
				else {
					// Whoever waited on either of the two can no longer be answered
					release_join_request(client_h);
					release_join_request(i);

					m_game->m_client_list[i]->m_req_join_party_client_h = client_h;
					hb::server::db::copy_text(m_game->m_client_list[i]->m_req_join_party_name, hb::server::wire_text(m_game->m_client_list[client_h]->m_char_name));
					m_game->send_notify_msg(0, i, Notify::QueryJoinParty, 0, 0, 0, m_game->m_client_list[client_h]->m_char_name);

					m_game->m_client_list[client_h]->m_req_join_party_client_h = i;
					hb::server::db::copy_text(m_game->m_client_list[client_h]->m_req_join_party_name, hb::server::wire_text(m_game->m_client_list[i]->m_char_name));
					m_game->m_client_list[client_h]->m_party_status = PartyStatus::Processing;
				}
				return;
			}
		break;

	case 2:
		if (m_game->m_client_list[client_h]->m_party_status == PartyStatus::Confirm) {
			std::memset(data, 0, sizeof(data));
			// party_operation reads PartyOpPayload with no msg_id prefix (3.82's gate server stripped it), so op 6 gets the
			// member list back to this client (HH-0218)
			hb::net::PartyOpPayload partyOp{};
			partyOp.op_type = 6;
			partyOp.client_h = static_cast<uint16_t>(client_h);
			hb::server::db::copy_text(partyOp.name, hb::server::wire_text(m_game->m_client_list[client_h]->m_char_name));
			partyOp.party_id = static_cast<uint16_t>(m_game->m_client_list[client_h]->m_party_id);
			std::memcpy(data, &partyOp, sizeof(partyOp));
			party_operation(data);
		}
		break;
	}
}

void PartyManager::request_create_party_handler(int client_h)
{
	char data[120]{};

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;

	if ((m_game->m_client_list[client_h]->m_party_id != 0) || (m_game->m_client_list[client_h]->m_party_status != PartyStatus::Null)) {
		return;
	}

	m_game->m_client_list[client_h]->m_party_status = PartyStatus::Processing;

	hb::net::PartyOpCreateRequest req{};
	req.op_type = 1;
	req.client_h = static_cast<uint16_t>(client_h);
	hb::server::db::copy_text(req.name, hb::server::wire_text(m_game->m_client_list[client_h]->m_char_name));
	std::memcpy(data, &req, sizeof(req));

	party_operation(data);

	hb::logger::log("Party create request: client={}", client_h);
}

void PartyManager::party_operation_result_handler(char* data)
{
	char name[12];
	int client_h, party_id, total;

	uint16_t opType = *reinterpret_cast<uint16_t*>(data);

	switch (opType) {
	case 1: {
		const auto& res = *reinterpret_cast<const hb::net::PartyOpResultWithStatus*>(data);
		client_h = static_cast<int>(res.client_h);
		hb::server::db::copy_text(name, hb::server::wire_text(res.name));
		party_id = static_cast<int>(res.party_id);

		party_operation_result_create(client_h, name, res.result, party_id);

		hb::logger::log("Party created: client={} party={}", client_h, party_id);
		break;
	}

	case 2: {
		const auto& res = *reinterpret_cast<const hb::net::PartyOpResultDelete*>(data);
		party_id = static_cast<int>(res.party_id);

		party_operation_result_delete(party_id);

		hb::logger::log("Party deleted: party={}", party_id);
		break;
	}

	case 3: {
		const auto& res = *reinterpret_cast<const hb::net::PartyOpCreateRequest*>(data);
		client_h = static_cast<int>(res.client_h);
		hb::server::db::copy_text(name, hb::server::wire_text(res.name));

		if ((client_h < 0) || (client_h >= MaxClients)) return;
		if (m_game->m_client_list[client_h] == 0) return;
		if (hb_stricmp(m_game->m_client_list[client_h]->m_char_name, name) != 0) return;

		for (int i = 0; i < hb::shared::limits::MaxPartyMembers; i++)
			if (m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].index[i] == client_h) {
				m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].index[i] = 0;
				m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].total_members--;

				hb::logger::log("Party {}: member {} left, total={}", m_game->m_client_list[client_h]->m_party_id, client_h, m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].total_members);
				break;
			}

		for (int i = 0; i < hb::shared::limits::MaxPartyMembers - 1; i++)
			if ((m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].index[i] == 0) && (m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].index[i + 1] != 0)) {
				m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].index[i] = m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].index[i + 1];
				m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].index[i + 1] = 0;
			}

		m_game->m_client_list[client_h]->m_party_id = 0;
		m_game->m_client_list[client_h]->m_party_status = PartyStatus::Null;

		hb::logger::log("Party status 0: {}", m_game->m_client_list[client_h]->m_char_name);

		m_game->send_notify_msg(0, client_h, Notify::Party, 8, 0, 0, 0);
		break;
	}

	case 4: {
		const auto& res = *reinterpret_cast<const hb::net::PartyOpResultWithStatus*>(data);
		client_h = static_cast<int>(res.client_h);
		hb::server::db::copy_text(name, hb::server::wire_text(res.name));
		party_id = static_cast<int>(res.party_id);

		party_operation_result_join(client_h, name, res.result, party_id);

		hb::logger::log("Party joined: client={} party={}", client_h, party_id);
		break;
	}

	case 5: {
		const auto& res = *reinterpret_cast<const hb::net::PartyOpResultInfoHeader*>(data);
		client_h = static_cast<int>(res.client_h);
		hb::server::db::copy_text(name, hb::server::wire_text(res.name));
		total = static_cast<int>(res.total);

		char* memberList = data + sizeof(hb::net::PartyOpResultInfoHeader);
		party_operation_result_info(client_h, name, total, memberList);

		hb::logger::log("Party info: client={} total={}", client_h, total);
		break;
	}

	case 6: {
		const auto& res = *reinterpret_cast<const hb::net::PartyOpResultWithStatus*>(data);
		client_h = static_cast<int>(res.client_h);
		hb::server::db::copy_text(name, hb::server::wire_text(res.name));
		party_id = static_cast<int>(res.party_id);

		party_operation_result_dismiss(client_h, name, res.result, party_id);

		hb::logger::log("Party dismissed: client={} party={}", client_h, party_id);
		break;
	}
	}
}

void PartyManager::party_operation_result_create(int client_h, char* name, int result, int party_id)
{
	if ((client_h < 0) || (client_h >= MaxClients)) return;

	char data[120];
	

	if (m_game->m_client_list[client_h] == 0) return;
	if (hb_stricmp(m_game->m_client_list[client_h]->m_char_name, name) != 0) return;

	switch (result) {
	case 0:
		if (m_game->m_client_list[client_h]->m_party_status != PartyStatus::Processing) return;
		if (hb_stricmp(m_game->m_client_list[client_h]->m_char_name, name) != 0) return;

		// The requester this party was for is refused; a member never loses his party here
		m_game->m_client_list[client_h]->m_party_status = (m_game->m_client_list[client_h]->m_party_id != 0) ? PartyStatus::Confirm : PartyStatus::Null;
		release_join_request(client_h);
		m_game->send_notify_msg(0, client_h, Notify::Party, 1, 0, 0, 0);
		break;

	case 1:
		if (m_game->m_client_list[client_h]->m_party_status != PartyStatus::Processing) return;
		if (hb_stricmp(m_game->m_client_list[client_h]->m_char_name, name) != 0) return;

		m_game->m_client_list[client_h]->m_party_id = party_id;
		m_game->m_client_list[client_h]->m_party_status = PartyStatus::Confirm;
		m_game->send_notify_msg(0, client_h, Notify::Party, 1, 1, 0, 0);

		for(int i = 0; i < hb::shared::limits::MaxPartyMembers; i++)
			if (m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].index[i] == 0) {
				m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].index[i] = client_h;
				m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].total_members++;
				hb::logger::log("Party {}: member {} added, total={}", m_game->m_client_list[client_h]->m_party_id, client_h, m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].total_members);
				break;
			}

		if ((m_game->m_client_list[client_h]->m_req_join_party_client_h != 0) && (strlen(m_game->m_client_list[client_h]->m_req_join_party_name) != 0)) {
			std::memset(data, 0, sizeof(data));
			hb::net::PartyOpPayload partyOp{};
			partyOp.op_type = 3;
			partyOp.client_h = static_cast<uint16_t>(m_game->m_client_list[client_h]->m_req_join_party_client_h);
			hb::server::db::copy_text(partyOp.name, hb::server::wire_text(m_game->m_client_list[client_h]->m_req_join_party_name));
			partyOp.party_id = static_cast<uint16_t>(m_game->m_client_list[client_h]->m_party_id);
			std::memcpy(data, &partyOp, sizeof(partyOp));
			party_operation(data);
			m_game->m_client_list[client_h]->m_req_join_party_client_h = 0;
			std::memset(m_game->m_client_list[client_h]->m_req_join_party_name, 0, sizeof(m_game->m_client_list[client_h]->m_req_join_party_name));
		}
		break;
	}
}

/// <summary>Queues the event for peers before their membership update.</summary>
static void send_party_member_notice(CGame& game, int client_h, std::string_view key, std::string_view member_name)
{
	member_name = member_name.substr(0, hb::shared::limits::CharNameLen - 1);
	if (hb::server::wire_text(game.m_client_list[client_h]->m_char_name) != member_name)
		hb::server::notify_sender::send_notice(game, client_h, key, {{"player_name", member_name}});
}

void PartyManager::party_operation_result_join(int client_h, char* name, int result, int party_id)
{
	if ((client_h < 0) || (client_h >= MaxClients)) return;

	

	if (m_game->m_client_list[client_h] == 0) return;

	switch (result) {
	case 0:
		if (m_game->m_client_list[client_h]->m_party_status != PartyStatus::Processing) return;
		if (hb_stricmp(m_game->m_client_list[client_h]->m_char_name, name) != 0) return;

		m_game->m_client_list[client_h]->m_party_id = 0;
		m_game->m_client_list[client_h]->m_party_status = PartyStatus::Null;
		m_game->send_notify_msg(0, client_h, Notify::Party, 4, 0, 0, name);

		m_game->m_client_list[client_h]->m_req_join_party_client_h = 0;
		std::memset(m_game->m_client_list[client_h]->m_req_join_party_name, 0, sizeof(m_game->m_client_list[client_h]->m_req_join_party_name));
		break;

	case 1:
		if (m_game->m_client_list[client_h]->m_party_status != PartyStatus::Processing) return;
		if (hb_stricmp(m_game->m_client_list[client_h]->m_char_name, name) != 0) return;

		m_game->m_client_list[client_h]->m_party_id = party_id;
		m_game->m_client_list[client_h]->m_party_status = PartyStatus::Confirm;
		send_party_member_notice(*m_game, client_h, "notice.party.member_joined", name);
		m_game->send_notify_msg(0, client_h, Notify::Party, 4, 1, 0, name);

		m_game->m_client_list[client_h]->m_req_join_party_client_h = 0;
		std::memset(m_game->m_client_list[client_h]->m_req_join_party_name, 0, sizeof(m_game->m_client_list[client_h]->m_req_join_party_name));

		for(int i = 0; i < hb::shared::limits::MaxPartyMembers; i++)
			if (m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].index[i] == 0) {
				m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].index[i] = client_h;
				m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].total_members++;

				hb::logger::log("PartyID:{} member:{} In(Join) Total:{}", m_game->m_client_list[client_h]->m_party_id, client_h, m_game->m_party_info[m_game->m_client_list[client_h]->m_party_id].total_members);
				break;
			}

		for(int i = 1; i < MaxClients; i++)
			if ((i != client_h) && (m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_party_id != 0) && (m_game->m_client_list[i]->m_party_id == party_id)) {
				send_party_member_notice(*m_game, i, "notice.party.member_joined", name);
				m_game->send_notify_msg(0, i, Notify::Party, 4, 1, 0, name);
			}
		break;
	}
}

void PartyManager::party_operation_result_dismiss(int client_h, char* name, int result, int party_id)
{
	

	if ((client_h < 1) || (client_h >= MaxClients)) return;
	if ((party_id < 1) || (party_id >= hb::server::party::MaxParty)) return;

	switch (result) {
	case 0:
		// No list entry: a player who was leaving keeps nothing of the party
		if ((m_game->m_client_list[client_h] != 0) && (m_game->m_client_list[client_h]->m_party_status == PartyStatus::Processing) && (m_game->m_client_list[client_h]->m_party_id == party_id) &&
			(hb_stricmp(m_game->m_client_list[client_h]->m_char_name, name) == 0)) {
			clear_party_slot(party_id, client_h);
			m_game->m_client_list[client_h]->m_party_id = 0;
			m_game->m_client_list[client_h]->m_party_status = PartyStatus::Null;
			release_join_request(client_h);
			m_game->send_notify_msg(0, client_h, Notify::Party, 8, 0, 0, 0);
		}
		break;

	case 1:
		if ((m_game->m_client_list[client_h] != 0) && (m_game->m_client_list[client_h]->m_party_status != PartyStatus::Processing)) return;
		if ((m_game->m_client_list[client_h] != 0) && (hb_stricmp(m_game->m_client_list[client_h]->m_char_name, name) != 0)) return;

		for(int i = 1; i < MaxClients; i++)
			if ((m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_party_id != 0) && (m_game->m_client_list[i]->m_party_id == party_id)) {
				send_party_member_notice(*m_game, i, "notice.party.member_withdrew", name);
				m_game->send_notify_msg(0, i, Notify::Party, 6, 1, 0, name);
			}

		clear_party_slot(party_id, client_h);

		if (m_game->m_client_list[client_h] != 0) {
			m_game->m_client_list[client_h]->m_party_id = 0;
			m_game->m_client_list[client_h]->m_party_status = PartyStatus::Null;
			release_join_request(client_h);
		}
		break;
	}
}

void PartyManager::party_operation_result_delete(int party_id)
{
	

	for(int i = 0; i < hb::shared::limits::MaxPartyMembers; i++)
	{
		m_game->m_party_info[party_id].index[i] = 0;
		m_game->m_party_info[party_id].total_members = 0;
	}

	for(int i = 1; i < MaxClients; i++)
		if ((m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_party_id == party_id)) {
			m_game->send_notify_msg(0, i, Notify::Party, 2, 0, 0, 0);
			m_game->m_client_list[i]->m_party_id = 0;
			m_game->m_client_list[i]->m_party_status = PartyStatus::Null;
			release_join_request(i);
			hb::logger::log("Notify delete party: {}", i);
		}
}

void PartyManager::party_operation_result_info(int client_h, char* name, int total, char* name_list)
{
	if ((client_h < 0) || (client_h >= MaxClients)) return;
	if (m_game->m_client_list[client_h] == 0) return;
	if (hb_stricmp(m_game->m_client_list[client_h]->m_char_name, name) != 0) return;
	if (m_game->m_client_list[client_h]->m_party_status != PartyStatus::Confirm) return;

	m_game->send_notify_msg(0, client_h, Notify::Party, 5, 1, total, name_list);
}

void PartyManager::request_delete_party_handler(int client_h)
{
	char data[120]{};

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_party_id != 0) {
		hb::net::PartyOpPayload partyOp{};
		partyOp.op_type = 4;
		partyOp.client_h = static_cast<uint16_t>(client_h);
		hb::server::db::copy_text(partyOp.name, hb::server::wire_text(m_game->m_client_list[client_h]->m_char_name));
		partyOp.party_id = static_cast<uint16_t>(m_game->m_client_list[client_h]->m_party_id);
		std::memcpy(data, &partyOp, sizeof(partyOp));
		// Before the call: party_operation answers inside it, and the dismissal needs Processing (2.20's answer came later)
		m_game->m_client_list[client_h]->m_party_status = PartyStatus::Processing;
		party_operation(data);
	}
}

void PartyManager::request_accept_join_party_handler(int client_h, int result)
{
	char data[120]{};
	int iH;

	if (m_game->m_client_list[client_h] == 0) return;

	switch (result) {
	case 0:
		iH = m_game->m_client_list[client_h]->m_req_join_party_client_h;
		if (m_game->m_client_list[iH] == 0) {
			return;
		}
		if (hb_stricmp(m_game->m_client_list[iH]->m_char_name, m_game->m_client_list[client_h]->m_req_join_party_name) != 0) {
			return;
		}
		if (m_game->m_client_list[iH]->m_party_status != PartyStatus::Processing) {
			return;
		}
		if ((m_game->m_client_list[iH]->m_req_join_party_client_h != client_h) || (hb_stricmp(m_game->m_client_list[iH]->m_req_join_party_name, m_game->m_client_list[client_h]->m_char_name) != 0)) {
			return;
		}

		m_game->send_notify_msg(0, iH, Notify::Party, 7, 0, 0, 0);
		hb::logger::log("Party join reject(3) ClientH:{} ID:{}", iH, m_game->m_client_list[iH]->m_party_id);

		m_game->m_client_list[iH]->m_party_id = 0;
		m_game->m_client_list[iH]->m_party_status = PartyStatus::Null;
		m_game->m_client_list[iH]->m_req_join_party_client_h = 0;
		std::memset(m_game->m_client_list[iH]->m_req_join_party_name, 0, sizeof(m_game->m_client_list[iH]->m_req_join_party_name));

		m_game->m_client_list[client_h]->m_req_join_party_client_h = 0;
		std::memset(m_game->m_client_list[client_h]->m_req_join_party_name, 0, sizeof(m_game->m_client_list[client_h]->m_req_join_party_name));
		break;

	case 1:
		if ((m_game->m_client_list[client_h]->m_party_status == PartyStatus::Confirm) && (m_game->m_client_list[client_h]->m_party_id != 0)) {
			iH = m_game->m_client_list[client_h]->m_req_join_party_client_h;
			if (m_game->m_client_list[iH] == 0) {
				return;
			}
			if (hb_stricmp(m_game->m_client_list[iH]->m_char_name, m_game->m_client_list[client_h]->m_req_join_party_name) != 0) {
				return;
			}
			if (m_game->m_client_list[iH]->m_party_status != PartyStatus::Processing) {
				return;
			}
			if ((m_game->m_client_list[iH]->m_req_join_party_client_h != client_h) || (hb_stricmp(m_game->m_client_list[iH]->m_req_join_party_name, m_game->m_client_list[client_h]->m_char_name) != 0)) {
				return;
			}

			std::memset(data, 0, sizeof(data));
			hb::net::PartyOpPayload partyOp{};
			partyOp.op_type = 3;
			partyOp.client_h = static_cast<uint16_t>(m_game->m_client_list[client_h]->m_req_join_party_client_h);
			hb::server::db::copy_text(partyOp.name, hb::server::wire_text(m_game->m_client_list[client_h]->m_req_join_party_name));
			partyOp.party_id = static_cast<uint16_t>(m_game->m_client_list[client_h]->m_party_id);
			std::memcpy(data, &partyOp, sizeof(partyOp));
			party_operation(data);
		}
		else {
			iH = m_game->m_client_list[client_h]->m_req_join_party_client_h;
			if (m_game->m_client_list[iH] == 0) {
				return;
			}
			if (hb_stricmp(m_game->m_client_list[iH]->m_char_name, m_game->m_client_list[client_h]->m_req_join_party_name) != 0) {
				return;
			}
			if (m_game->m_client_list[iH]->m_party_status != PartyStatus::Processing) {
				return;
			}
			if ((m_game->m_client_list[iH]->m_req_join_party_client_h != client_h) || (hb_stricmp(m_game->m_client_list[iH]->m_req_join_party_name, m_game->m_client_list[client_h]->m_char_name) != 0)) {
				return;
			}

			if (m_game->m_client_list[client_h]->m_party_status == PartyStatus::Null) {
				request_create_party_handler(client_h);
			}
			else {
			}
		}
		break;
	}
}

void PartyManager::party_operation(char* data)
{
	char name[12], msg_data[120]{};

	const auto& req = *reinterpret_cast<const hb::net::PartyOpPayload*>(data);
	uint16_t request_type = req.op_type;
	int gsch = static_cast<int>(req.client_h);
	hb::server::db::copy_text(name, hb::server::wire_text(req.name));
	int party_id = static_cast<int>(req.party_id);

	hb::logger::log("Party Operation Type: {} Name: {} PartyID:{}", request_type, name, party_id);

	switch (request_type) {
	case 1: {
		party_id = m_game->m_party_manager->create_new_party_id(name);

		hb::net::PartyOpResultWithStatus result{};
		result.op_type = 1;
		result.result = static_cast<uint8_t>(party_id != 0 ? 1 : 0);
		result.client_h = static_cast<uint16_t>(gsch);
		hb::server::db::copy_text(result.name, hb::server::wire_text(name));
		result.party_id = static_cast<uint16_t>(party_id);
		std::memcpy(msg_data, &result, sizeof(result));

		party_operation_result_handler(msg_data);
		// Refused by the client's state: the list keeps no entry
		if ((party_id != 0) && (is_in_party(gsch, party_id, name) == false)) drop_member_entry(party_id, name);
		break;
	}

	case 2:
		break;

	case 3: {
		int ret = m_game->m_party_manager->add_member(party_id, name);

		hb::net::PartyOpResultWithStatus result{};
		result.op_type = 4;
		result.result = static_cast<uint8_t>(ret);
		result.client_h = static_cast<uint16_t>(gsch);
		hb::server::db::copy_text(result.name, hb::server::wire_text(name));
		result.party_id = static_cast<uint16_t>(party_id);
		std::memcpy(msg_data, &result, sizeof(result));

		party_operation_result_handler(msg_data);
		// Refused by the client's state: the list keeps no entry
		if ((ret != 0) && (is_in_party(gsch, party_id, name) == false)) drop_member_entry(party_id, name);
		break;
	}

	case 4: {
		int ret = m_game->m_party_manager->remove_member(party_id, name);

		hb::net::PartyOpResultWithStatus result{};
		result.op_type = 6;
		result.result = static_cast<uint8_t>(ret);
		result.client_h = static_cast<uint16_t>(gsch);
		hb::server::db::copy_text(result.name, hb::server::wire_text(name));
		result.party_id = static_cast<uint16_t>(party_id);
		std::memcpy(msg_data, &result, sizeof(result));

		party_operation_result_handler(msg_data);
		break;
	}

	case 5:
		m_game->m_party_manager->check_party_member(gsch, party_id, name);
		break;

	case 6:
		m_game->m_party_manager->get_party_info(gsch, name, party_id);
		break;

	case 7:
		m_game->m_party_manager->set_server_change_status(name, party_id);
		break;
	}
}
