#include "broadcast.h"

// The server folder is not on the Visual Studio include path: its headers are reached relative to this file.
#include "../game.h"
#include "entity/owner_class.h"
#include "../entity_stream.h"

namespace hb::server::action
{

void broadcast_motion(CGame& game, entity_ref actor, int action, const motion_payload& payload)
{
	hb::server::entity_stream::send_event_to_near_client_type_a(game, static_cast<short>(actor.handle), actor.owner_type,
		static_cast<uint16_t>(action), payload.v1, payload.v2, payload.v3);
}

} // namespace hb::server::action
