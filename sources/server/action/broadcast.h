// broadcast.h: the one broadcast of an entity's motion (HH-0132, P1b of the action-system overhaul; NPCs HH-0135).
//
// Every accepted player motion and every NPC AI motion goes to the clients near the actor as one entity event: the
// action and three values whose meaning depends on the action (entity_stream turns them into an EntityUpdates entry).
// A player action's values come from its own payload builder (actions without one send zeros); an NPC's from its
// request.

#pragma once

#include "action_pipeline.h"
#include "reactions.h"

class CGame;
class CClient;

namespace hb::server::action
{

// The event's three values (entity_stream::entity_event).
struct motion_payload
{
	int v1 = 0;
	short v2 = 0;
	short v3 = 0;
};

// The values the action's builder makes from the request and the player. Reads only.
[[nodiscard]] motion_payload build_motion_payload(const CClient& client, const motion_request& request);

// Sends the action to the clients near the actor, a player or an NPC (send_event_to_near_client_type_a picks them,
// unchanged).
void broadcast_motion(CGame& game, entity_ref actor, int action, const motion_payload& payload);

} // namespace hb::server::action
