#pragma once

#include <cstdint>

// What an entity update is about (HH-0207): every EntityUpdates entry carries it, so the client tells a player from a
// creature without guessing from the id. Two bits on the wire (packet_entity.h); 2 and 3 are free.
namespace hb::shared::entity_kind
{
	enum type : uint8_t
	{
		player = 0,
		creature = 1,
	};
}
