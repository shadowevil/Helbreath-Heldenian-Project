#pragma once

#include "packet_headers.h"

#include <cstdint>

// The server's replies to a CommandMotion request (msg_id ResponseMotion). Exactly one reply per request that
// reaches the server's action pipeline, and each echoes the request's seq: MoveConfirm for an accepted step
// (Move, Run, DamageMove, AttackMove), MotionConfirm for an accepted stop, Attack, GetItem or Magic, MotionReject
// for any refusal. A killed or loading player's requests get no reply, nor does a request shorter than its struct
// (it never reaches the pipeline).

namespace hb {
namespace net {
	HB_PACK_BEGIN
	// msg_type MoveConfirm, followed by the map data for the new view edge. x, y: the new view origin (the
	// player's tile minus the view centre).
	struct HB_PACKED PacketResponseMotionMoveConfirm
	{
		PacketHeader header;
		std::uint16_t seq;
		std::int16_t x;
		std::int16_t y;
		std::uint8_t dir;
		std::uint8_t stamina_cost;
		std::uint8_t occupy_status;
		std::int32_t hp;
	};

	// msg_type MotionConfirm.
	struct HB_PACKED PacketResponseMotionConfirm
	{
		PacketHeader header;
		std::uint16_t seq;
	};

	// msg_type MotionReject. x, y, dir: where the server has the player (absolute tile). reason:
	// hb::shared::action::motion_reject. wait_ms: for too_fast, how long until the server admits a request again
	// (0 when only the client clock was too fast); 0 for every other reason.
	struct HB_PACKED PacketResponseMotionReject
	{
		PacketHeader header;
		std::uint16_t seq;
		std::int16_t x;
		std::int16_t y;
		std::uint8_t dir;
		std::uint8_t reason;
		std::uint16_t wait_ms;
	};
	HB_PACK_END

	// The motion reply wire sizes: the client ignores a reply shorter than its struct.
	static_assert(sizeof(PacketResponseMotionMoveConfirm) == 19, "PacketResponseMotionMoveConfirm wire size changed");
	static_assert(sizeof(PacketResponseMotionConfirm) == 8, "PacketResponseMotionConfirm wire size changed");
	static_assert(sizeof(PacketResponseMotionReject) == 16, "PacketResponseMotionReject wire size changed");
}
}
