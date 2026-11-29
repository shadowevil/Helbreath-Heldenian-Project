#pragma once

#include "packet_common.h"
#include "packet_headers.h"
#include "net_constants.h"

#include <cstdint>

namespace hb {
namespace net {
	HB_PACK_BEGIN

	/// <summary>The server-internal party operation payload, used by ops 3 (join check), 4 (dismiss), 5 (get info) and 6 (timeout dismiss).</summary>
	/// <tags>party, party operation, server internal</tags>
	struct HB_PACKED PartyOpPayload {
		std::uint16_t op_type;
		std::uint16_t client_h;
		char name[hb::shared::limits::CharNameLen];
		std::uint16_t party_id;
	};

	/// <summary>A party create request, PartyOpPayload without the party_id; also the member check (op 3) from the party manager.</summary>
	/// <tags>party, party operation, create</tags>
	struct HB_PACKED PartyOpCreateRequest {
		std::uint16_t op_type;
		std::uint16_t client_h;
		char name[hb::shared::limits::CharNameLen];
	};

	/// <summary>A party result with a status byte: the create result (case 1), join result (case 4) and dismiss result (case 6).</summary>
	/// <tags>party, party operation, result</tags>
	struct HB_PACKED PartyOpResultWithStatus {
		std::uint16_t op_type;
		std::uint8_t result;
		std::uint16_t client_h;
		char name[hb::shared::limits::CharNameLen];
		std::uint16_t party_id;
	};

	/// <summary>A party delete result.</summary>
	/// <tags>party, party operation, delete</tags>
	struct HB_PACKED PartyOpResultDelete {
		std::uint16_t op_type;
		std::uint16_t party_id;
	};

	/// <summary>The head of a party info result: total member names of 11 bytes each (name[10] and a pad byte) follow.</summary>
	/// <tags>party, party operation, member list</tags>
	struct HB_PACKED PartyOpResultInfoHeader {
		std::uint16_t op_type;
		std::uint16_t client_h;
		char name[hb::shared::limits::CharNameLen];
		std::uint16_t total;
	};

	struct HB_PACKED PacketPartyRequest {
		PacketHeader header;
		std::uint16_t op_type;
		std::uint16_t client_h;
		char name[hb::shared::limits::CharNameLen];
		std::uint16_t party_id;
	};

	struct HB_PACKED PacketPartyMemberList {
		PacketHeader header;
		std::uint16_t op_type;
		std::uint16_t client_h;
		char name[hb::shared::limits::CharNameLen];
		std::uint16_t member_count;
	};

	HB_PACK_END
}
}
