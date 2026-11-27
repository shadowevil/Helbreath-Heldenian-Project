// entity_stream.h: the one server path for entity (player and NPC) updates to clients (HH-0207, cycle E3).
//
// Owns viewer selection (who is near the subject), the per-viewer build (status relationship, side filters, admin
// invisibility) and the one send point. CGame::send_event_to_near_client_type_a is a thin adapter over publish, so
// its call sites stay as they are. The packets are the old EventMotion / EventLog layouts, byte for byte.

#pragma once

#include "action/reactions.h"
#include <cstdint>
#include <optional>

class CGame;
class CClient;

namespace hb::server::entity_stream
{

// Admin invisibility: a viewer of the same or a lower admin level does not see the player at all (the player still
// sees itself). The one rule for every path that could reveal a player to another (publish, the full-object reply,
// the Debug /traffic chat command).
[[nodiscard]] bool hidden_from(const CClient& owner, int owner_h, const CClient& viewer, int viewer_h);

// One event about the subject, in the (msg_id, msg_type, v1..v3) form of the 3.82 broadcast.
struct entity_event
{
	uint32_t msg_id = 0;
	uint16_t msg_type = 0;
	int v1 = 0;
	short v2 = 0;
	short v3 = 0;
};

// Sends the event to every client near the subject (a player or an NPC), each in the form its distance calls for.
// Send failures are logged, never acted on: a dead socket is cleaned up by its own read path.
void publish(CGame& game, action::entity_ref subject, const entity_event& event);

// Sends the viewer one full-object stop packet for the subject (the reply to request_full_object_data), built with the
// same per-viewer rules as publish (same map and widest broadcast range, admin invisibility, side filter, invisible /
// GM flags). Returns the send result for the caller to act on, or nothing when nothing was sent: the subject does not
// exist or this viewer may not see it.
[[nodiscard]] std::optional<int> send_full_object(CGame& game, int viewer_h, action::entity_ref subject);

} // namespace hb::server::entity_stream
