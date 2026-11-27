// entity_stream.h: the one server path for entity (player and NPC) updates to clients (HH-0207).
//
// Owns viewer selection (who is near the subject), the per-viewer build (status relationship, side filters, admin
// invisibility) and the one send point. Every update is an EntityUpdates entry (packet/packet_entity.h) appended to
// the viewer's open batch; flush sends the batches once per main-loop pass. CGame::send_event_to_near_client_type_a
// is a thin adapter over publish.

#pragma once

#include "action/reactions.h"
#include <cstdint>

class CGame;
class CClient;

namespace hb::server::entity_stream
{

// Admin invisibility: a viewer of the same or a lower admin level does not see the player at all (the player still
// sees itself). The one rule for every path that could reveal a player to another (publish, the full-object reply,
// the Debug /traffic chat command).
[[nodiscard]] bool hidden_from(const CClient& owner, int owner_h, const CClient& viewer, int viewer_h);

// One event about the subject, in the (msg_type, v1..v3) form of the 3.82 broadcast: msg_type is a Type:: action,
// or MsgType::Confirm / Reject for entering and leaving view.
struct entity_event
{
	uint16_t msg_type = 0;
	int v1 = 0;
	short v2 = 0;
	short v3 = 0;
};

// Appends the event to the batch of every client near the subject (a player or an NPC), with the body when that
// viewer's distance calls for it. An event with no entry op, or one the wire cannot carry, is logged and dropped.
void publish(CGame& game, action::entity_ref subject, const entity_event& event);

// Appends one stop entry with the whole body for the subject to the viewer's batch (the reply to
// request_full_object_data), built with the same per-viewer rules as publish (same map and widest broadcast range,
// admin invisibility, side filter, invisible / GM flags). Nothing is sent when the subject does not exist or this
// viewer may not see it.
void send_full_object(CGame& game, int viewer_h, action::entity_ref subject);

// Re-introduces a player whom some viewers may not hold (admin invisibility toggled): an appear with the whole body to
// every viewer that may see the player, the owner excepted (an appear would place its own walking character back on
// the server tile), then a state to all of them and the owner (its own status). A state alone would reach a viewer
// that holds no such entity, and the client only updates an entity it holds with a state (HH-0240).
void reintroduce_player(CGame& game, int owner_h);

// Sends every open batch, in the order the clients opened them. Send failures are logged, never acted on: a dead
// socket is cleaned up by its own read path.
void flush(CGame& game);

} // namespace hb::server::entity_stream
