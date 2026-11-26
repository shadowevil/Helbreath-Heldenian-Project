// broadcast.h: the one broadcast of a player's accepted motion (HH-0132, P1b of the action-system overhaul).
//
// Every accepted motion goes to the clients near the player as one EventMotion, in the 3.82 layout: the action as
// the message type and three values whose meaning depends on the action. Each action's values come from its own
// payload builder; actions without one send zeros.

#pragma once

#include "action_pipeline.h"

class CGame;
class CClient;

namespace hb::server::action
{

// EventMotion's three values, in their wire types.
struct motion_payload
{
	int v1 = 0;
	short v2 = 0;
	short v3 = 0;
};

// The values the action's builder makes from the request and the player. Reads only.
[[nodiscard]] motion_payload build_motion_payload(const CClient& client, const motion_request& request);

// Sends the accepted action to the clients near client_h (send_event_to_near_client_type_a picks them, unchanged).
void broadcast_motion(CGame& game, int client_h, int action, const motion_payload& payload);

} // namespace hb::server::action
