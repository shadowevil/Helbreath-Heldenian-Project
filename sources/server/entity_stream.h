// entity_stream.h: the one server path for entity (player and NPC) updates to clients (HH-0207).
//
// Owns viewer selection (who knows the subject or has it in interest), the per-viewer build (status relationship,
// side filters, admin invisibility) and the one send point. Every update is an EntityUpdates entry
// (packet/packet_entity.h) appended to the viewer's open batch; flush sends the batches once per main-loop pass.
// send_event_to_near_client_type_a is a thin adapter over publish.
//
// Streaming rule (HH-0248, d-067): each client has a known set of entity wire ids. The client holds exactly the
// entities in its set: an entity enters the set when the client is sent its body (map data, an appear, a body entry)
// and leaves it with a leave entry. reconcile is the one primitive that keeps the set equal to the entities in the
// client's interest.

#pragma once

#include "action/reactions.h"
#include "object_id_range.h"
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

class CGame;
class CClient;
class CItem;

namespace hb::server::entity_stream
{

// The entity wire ids one client holds: players 1..PlayerMax-1, NPCs NpcMin.. (handle + NpcMin). A fixed bitset
// (3,752 B per client), kept as words so that for_each visits only the set bits.
class known_entities
{
public:
	[[nodiscard]] bool test(std::uint16_t id) const
	{
		return (id < capacity) && ((m_words[id / word_bits] >> (id % word_bits)) & 1u);
	}
	void set(std::uint16_t id)
	{
		if (id < capacity) m_words[id / word_bits] |= (std::uint64_t{1} << (id % word_bits));
	}
	void reset(std::uint16_t id)
	{
		if (id < capacity) m_words[id / word_bits] &= ~(std::uint64_t{1} << (id % word_bits));
	}
	void clear() { m_words.fill(0); }

	// Calls visit(id) for every set id, ascending. visit may reset the current id.
	template <typename visitor>
	void for_each(visitor&& visit) const
	{
		for (std::size_t word = 0; word < m_words.size(); word++)
		{
			for (std::uint64_t bits = m_words[word]; bits != 0; bits &= bits - 1)
				visit(static_cast<std::uint16_t>(word * word_bits + static_cast<std::size_t>(std::countr_zero(bits))));
		}
	}

private:
	static constexpr std::size_t capacity = hb::shared::object_id::NpcMax;
	static constexpr std::size_t word_bits = 64;
	std::array<std::uint64_t, (capacity + word_bits - 1) / word_bits> m_words{};
};

/// <summary>Admin invisibility: a viewer of the same or a lower admin level does not see the player at all (the player still sees itself).</summary>
/// <tags>admin, invisible, visibility</tags>
/// <remarks>The one rule for every path that could reveal a player to another (publish, reconcile, map data, the Debug /traffic chat command).</remarks>
[[nodiscard]] bool hidden_from(const CClient& owner, int owner_h, const CClient& viewer, int viewer_h);

/// <summary>The viewer's interest: same map, and (x, y) within x +-RangeX (12), y +-CenterY (9) of the viewer.</summary>
/// <remarks>This is the core the client always keeps on a step, and the window init map data covers.</remarks>
[[nodiscard]] bool in_interest(const CClient& viewer, int map_index, int x, int y);

/// <summary>Whether the viewer's client can hold the tile (x, y) of a map: column -RangeX..+(RangeX + 1), row -CenterY..+(CenterY + 1) relative to the viewer.</summary>
/// <remarks>This is the union of every window a step leaves the client with (column +13 survives a N, S, W, SW or NW step; row +10 a N, E, NE or NW step), so a pickup or removal update for a ground item or a dynamic object there is never missed. Neither kind moves, so the tiles of the window are their known set.</remarks>
[[nodiscard]] bool holds_tile(const CClient& viewer, int map_index, int x, int y);

// One event about the subject, in the (msg_type, v1..v3) form of the 3.82 broadcast: msg_type is a Type:: action,
// or MsgType::Confirm / Reject for entering and leaving view.
struct entity_event
{
	uint16_t msg_type = 0;
	int v1 = 0;
	short v2 = 0;
	short v3 = 0;
};

/// <summary>Appends the event to the batch of every client that knows the subject or has it in interest.</summary>
/// <tags>visibility, interest, known set, broadcast</tags>
/// <remarks>Each viewer is reconciled first: one that has just lost the subject gets a leave, one that has just gained it gets the body (as this event's own entry when its op can carry one, else an appear before it). Confirm reconciles and refreshes the body for clients that already know the subject; Reject is a leave to every client that knows it. An event with no entry op, or one the wire cannot carry, is logged and dropped.</remarks>
void publish(CGame& game, action::entity_ref subject, const entity_event& event);

/// <summary>Brings the viewer's knowledge of the subject in line with its interest: in and unknown gets an appear (a stop entry with the whole body) and sets the bit; out of interest, hidden or gone and known gets a leave and clears the bit.</summary>
/// <tags>visibility, interest, known set</tags>
/// <remarks>The viewer's own player is always known and never sent. Returns whether the subject was known before the call.</remarks>
bool reconcile(CGame& game, int viewer_h, action::entity_ref subject);

/// <summary>Reconcile for the subject against every client (a visibility change of the subject).</summary>
/// <tags>visibility, interest, known set</tags>
void reconcile_subject(CGame& game, action::entity_ref subject);

/// <summary>Reconcile for the viewer against every entity on the tiles of its interest and every id it knows (after its window moved: a MoveConfirm, init data).</summary>
/// <tags>visibility, interest, known set, movement</tags>
/// <remarks>A known id whose slot is gone is cleared with a leave.</remarks>
void reconcile_viewer(CGame& game, int viewer_h);

/// <summary>Records that a map data entry about the subject was written for the viewer (it carries the whole body).</summary>
/// <remarks>The viewer's own player is not recorded.</remarks>
void mark_known(CClient& viewer, int viewer_h, action::entity_ref subject);

/// <summary>Sends every open batch, in the order the clients opened them.</summary>
/// <tags>batching, main loop, send</tags>
/// <remarks>Send failures are logged, never acted on: a dead socket is cleaned up by its own read path.</remarks>
void flush(CGame& game);

} // namespace hb::server::entity_stream

namespace hb::server::entity_stream
{

/// <summary>One entity event (a Type:: action, or MsgType::Confirm / Reject for enter and leave view) to the clients near the owner, as EntityUpdates entries (entity_stream::publish).</summary>
/// <tags>entity stream</tags>
void send_event_to_near_client_type_a(CGame& game, short owner_h, char owner_type, uint16_t msg_type, int v1, short v2, short v3);

/// <summary>Sends every client's open EntityUpdates batch; once per main-loop pass (wmain), after everything that publishes.</summary>
/// <tags>entity stream</tags>
void flush_entity_batches(CGame& game);

void send_event_to_near_client_type_b(CGame& game, uint32_t msg_id, uint16_t msg_type, char map_index, short sX, short sY, short v1, short v2, short v3, short v4 = 0);

/// <summary>EventCommon Magic (PacketEventMagicEffect) to the clients that see the caster's tile: a spell visual from sX, sY to dX, dY.</summary>
/// <tags>magic, spell, effect, event</tags>
/// <remarks>effect_type is the magic id + 100 (10 for the scan visual); caster_type the caster's owner type.</remarks>
void send_magic_effect_event(CGame& game, char map_index, short sX, short sY, short dX, short dY, short effect_type, short caster_type);

void send_event_to_near_client_type_b(CGame& game, uint32_t msg_id, uint16_t msg_type, char map_index, short sX, short sY, short v1, short v2, short v3, uint32_t v4 = 0);

void send_ground_item_event(CGame& game, uint16_t msg_type, char map_index, short sX, short sY, const CItem* item);

/// <summary>A dynamic object appearing (Confirm) or leaving (Reject) on a tile: it goes to every client that can hold the tile.</summary>
void send_dynamic_object_event(CGame& game, uint16_t msg_type, char map_index, short sX, short sY, short type, short index);

} // namespace hb::server::entity_stream
