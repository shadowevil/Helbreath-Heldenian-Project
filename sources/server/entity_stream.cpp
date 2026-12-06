#include "entity_stream.h"
#include "random_util.h"
#include "game.h"
#include "client.h"
#include "spectate.h"
#include "entity_manager.h"
#include "combat_manager.h"
#include "object_id_range.h"
#include "packet/shared_packets.h"
#include "game/action/action_def.h"
#include "game/action/action_result.h"
#include "log.h"
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <span>
#include "map_data_compose.h"
#include "net_messages.h"
#include "net_constants.h"
#include "item.h"
#include "wire_text.h"
#include "db/text_copy.h"

namespace shared_net = hb::shared::net;
namespace sentinel = hb::shared::action::Sentinel;
namespace damage_flag = hb::shared::action::damage_flag;
namespace owner_class = hb::shared::owner_class;
namespace view = hb::shared::view;
namespace object_id = hb::shared::object_id;
namespace entity_kind = hb::shared::entity_kind;
namespace entity_op = hb::net::entity_op;

namespace hb::server::entity_stream
{

bool hidden_from(const CClient& owner, int owner_h, const CClient& viewer, int viewer_h)
{
	return owner.m_is_admin_invisible && (viewer_h != owner_h) && (viewer.m_admin_level <= owner.m_admin_level);
}

bool in_interest(const CClient& viewer, int map_index, int x, int y)
{
	return (viewer.m_map_index == map_index) && (std::abs(x - viewer.m_x) <= view::RangeX) &&
		(std::abs(y - viewer.m_y) <= view::CenterY);
}

bool holds_tile(const CClient& viewer, int map_index, int x, int y)
{
	const int dx = x - viewer.m_x;
	const int dy = y - viewer.m_y;
	return (viewer.m_map_index == map_index) && (dx >= -view::RangeX) && (dx <= view::RangeX + 1) &&
		(dy >= -view::CenterY) && (dy <= view::CenterY + 1);
}

namespace
{

/// <summary>The entry op of an event: an action's wire_op column (the values differ from Type::, Dying is 10 there and state is 10 here), or appear and leave for the EventLog Confirm and Reject.</summary>
std::optional<entity_op::type> op_for(uint16_t msg_type)
{
	if (msg_type == shared_net::MsgType::Confirm) return entity_op::appear;
	if (msg_type == shared_net::MsgType::Reject) return entity_op::leave;
	if (const hb::shared::action::action_def* row = hb::shared::action::find_def(msg_type)) return row->wire_op;
	return std::nullopt;
}

/// <summary>The owner itself hears about its own idle state, damage, death and entering view.</summary>
bool owner_receives(entity_op::type op)
{
	return (op == entity_op::state) || (op == entity_op::damage) || (op == entity_op::dying) || (op == entity_op::appear);
}

/// <summary>The damage part: the server's damage sentinels leave the wire as flags.</summary>
hb::net::EntityDamage make_damage(const entity_event& event)
{
	hb::net::EntityDamage damage{};
	damage.attacker_weapon = static_cast<std::uint8_t>(event.v2);
	switch (event.v1)
	{
	case sentinel::DamageImmune:
		damage.flags = damage_flag::immune;
		break;
	case sentinel::MagicFailed:
		damage.flags = damage_flag::magic_failed;
		break;
	default:
		damage.damage = static_cast<std::int32_t>(event.v1);
		break;
	}
	return damage;
}

/// <summary>The entry every viewer shares, without the body.</summary>
/// <remarks>Attack values are the target tile, sent relative to the owner.</remarks>
hb::net::entity_entry make_entry(entity_op::type op, entity_kind::type kind, std::uint16_t id, direction dir, short x,
	short y, const entity_event& event)
{
	hb::net::entity_entry entry;
	entry.op = op;
	entry.kind = kind;
	entry.object_id = id;
	entry.dir = static_cast<std::uint8_t>(dir);
	entry.pos = {x, y};
	entry.attack.target_dx = static_cast<std::int8_t>(event.v1 - x);
	entry.attack.target_dy = static_cast<std::int8_t>(event.v2 - y);
	entry.attack.attack_type = static_cast<std::int16_t>(event.v3);
	entry.magic.magic_type = static_cast<std::int16_t>(event.v1);
	entry.damage = make_damage(event);
	return entry;
}

/// <summary>The player body as every viewer shares it; status carries the raw one and dead is 0 until a viewer's are set.</summary>
hb::net::EntityPlayerBody make_player_body(CGame& game, int owner_h)
{
	const CClient& owner = *game.m_client_list[owner_h];

	hb::net::EntityPlayerBody body{};
	body.type = owner.m_type;
	hb::server::db::copy_text(body.name, hb::server::wire_text(owner.m_char_name));
	body.appearance = hb::server::map_data_compose::build_broadcast_appearance(game, owner_h);
	body.status = owner.m_status;
	return body;
}

/// <summary>The owner's status as this viewer sees it: the pk / citizenship flags and the relationship are per viewer, the poisoned / illusion effects are hidden from the other side, and an admin-invisible owner is flagged invisible + GM.</summary>
/// <tags>status, pk, illusion, invisible, relationship</tags>
hb::shared::entity::PlayerStatus player_status_for(CGame& game, int owner_h, int viewer_h)
{
	const CClient& owner = *game.m_client_list[owner_h];
	const CClient& viewer = *game.m_client_list[viewer_h];

	auto status = owner.m_status;
	status.pk = (owner.m_player_kill_count != 0) ? 1 : 0;
	status.citizen = (owner.m_side != 0) ? 1 : 0;
	status.aresden = (owner.m_side == 1) ? 1 : 0;
	status.hunter = owner.m_is_player_civil ? 1 : 0;
	status.relationship = game.m_combat_manager->get_player_relationship(owner_h, viewer_h);
	if ((owner.m_side != viewer.m_side) && (viewer_h != owner_h))
	{
		status.poisoned = false;
		status.illusion = false;
	}
	if (owner.m_is_admin_invisible)
	{
		status.invisibility = true;
		status.gm_mode = true;
	}
	return status;
}

hb::net::EntityCreatureBody make_creature_body(const CGame& game, int owner_h)
{
	const CNpc& owner = *game.m_npc_list[owner_h];

	hb::net::EntityCreatureBody body{};
	body.config_id = owner.m_npc_config_id;
	// Not text: the 5 bytes of the NPC's internal name fill the field with no terminator, so it is copied byte for byte
	std::memcpy(body.name, owner.m_name, sizeof(body.name));
	body.appearance = owner.m_appearance;
	body.status = owner.m_status;
	return body;
}

std::uint16_t wire_id(action::entity_ref subject)
{
	return static_cast<std::uint16_t>((subject.owner_type == owner_class::Player) ? subject.handle
		: subject.handle + object_id::NpcMin);
}

action::entity_ref ref_of(std::uint16_t id)
{
	if (object_id::is_player_id(id)) return {id, owner_class::Player};
	return {object_id::ToNpcIndex(id), owner_class::Npc};
}

entity_kind::type kind_of(std::uint16_t id)
{
	return object_id::is_player_id(id) ? entity_kind::player : entity_kind::creature;
}

// A subject as the stream sees it, read once per call. player is set for a player subject only.
struct subject_view
{
	action::entity_ref ref;
	entity_kind::type kind = entity_kind::player;
	std::uint16_t id = 0;
	int map_index = 0;
	short x = 0;
	short y = 0;
	direction dir{};
	bool killed = false;
	const CClient* player = nullptr;
};

/// <summary>The subject, or nothing when its handle is out of range or its slot is empty.</summary>
/// <remarks>Any owner type but Player is an NPC, as publish has always taken it.</remarks>
std::optional<subject_view> view_of(const CGame& game, action::entity_ref subject)
{
	if (subject.owner_type == owner_class::Player)
	{
		if ((subject.handle <= 0) || (subject.handle >= hb::server::config::MaxClients)) return std::nullopt;
		const CClient* owner = game.m_client_list[subject.handle];
		if (owner == nullptr) return std::nullopt;
		return subject_view{subject, entity_kind::player, wire_id(subject), owner->m_map_index, owner->m_x, owner->m_y,
			owner->m_dir, owner->m_is_killed, owner};
	}

	if ((subject.handle <= 0) || (subject.handle >= hb::server::config::MaxNpcs)) return std::nullopt;
	const CNpc* owner = game.m_npc_list[subject.handle];
	if (owner == nullptr) return std::nullopt;
	const action::entity_ref npc{subject.handle, owner_class::Npc};
	return subject_view{npc, entity_kind::creature, wire_id(npc), owner->m_map_index, owner->m_x, owner->m_y, owner->m_dir,
		owner->m_is_killed, nullptr};
}

bool is_self(const subject_view& who, int viewer_h)
{
	return (who.player != nullptr) && (who.ref.handle == viewer_h);
}

/// <summary>Whether the viewer should hold the subject: in its interest, and not a player hidden from it.</summary>
bool visible_to(const subject_view& who, const CClient& viewer, int viewer_h)
{
	if (!in_interest(viewer, who.map_index, who.x, who.y)) return false;
	return (who.player == nullptr) || !hidden_from(*who.player, who.ref.handle, viewer, viewer_h);
}

// The body every viewer shares, built once per subject; the per-viewer parts are set by attach_body.
struct shared_body
{
	hb::net::EntityPlayerBody player{};
	hb::net::EntityCreatureBody creature{};
};

shared_body make_body(CGame& game, const subject_view& who)
{
	shared_body body;
	if (who.player != nullptr)
		body.player = make_player_body(game, who.ref.handle);
	else
		body.creature = make_creature_body(game, who.ref.handle);
	return body;
}

/// <summary>Puts the subject's whole body on the entry as this viewer sees it.</summary>
void attach_body(CGame& game, hb::net::entity_entry& entry, const subject_view& who, const shared_body& body, int viewer_h,
	bool dead)
{
	entry.has_body = true;
	if (who.player != nullptr)
	{
		entry.player_body = body.player;
		entry.player_body.dead = dead ? 1 : 0;
		entry.player_body.status = player_status_for(game, who.ref.handle, viewer_h);
	}
	else
	{
		entry.creature_body = body.creature;
		entry.creature_body.dead = dead ? 1 : 0;
		entry.creature_body.status.relationship = game.m_entity_manager->get_npc_relationship(who.ref.handle, viewer_h);
	}
}

/// <summary>Calls visit(viewer_h, viewer) for each client, in the order of the client shortcut list.</summary>
template <typename visitor>
void for_each_client(CGame& game, visitor&& visit)
{
	for (int slot = 0; game.m_client_shortcut[slot] != 0; slot++)
	{
		const int viewer_h = game.m_client_shortcut[slot];
		CClient* viewer = game.m_client_list[viewer_h];
		if (viewer != nullptr) visit(viewer_h, *viewer);
	}
}

/// <summary>Whether a throttled log line may be written now: at most one per 5 s for each last_ms.</summary>
bool log_due(uint32_t& last_ms)
{
	const uint32_t now = GameClock::GetTimeMS();
	if (now - last_ms <= 5000) return false;
	last_ms = now;
	return true;
}

/// <summary>Logs a failed send of a viewer's batch.</summary>
void log_send_failure(int viewer_h, int ret)
{
	if ((ret != shared_net::socket::Event::QueueFull) && (ret != shared_net::socket::Event::SocketError) &&
		(ret != shared_net::socket::Event::SocketClosed) && (ret != shared_net::socket::Event::CriticalError))
		return;
	static uint32_t s_last_warn_ms = 0;
	if (log_due(s_last_warn_ms)) hb::logger::log("entity_stream: client={} ret={}", viewer_h, ret);
}

/// <summary>A batch key, as each 3.82 event drew one: it encrypts the batch an entry opens.</summary>
char next_key()
{
	return static_cast<char>(hb::server::random_util::below(255) + 1);
}

/// <summary>The one place an entity entry is handed to a viewer: encoded, then appended to the viewer's open batch.</summary>
/// <remarks>Returns false when the entry is not valid on the wire and nothing was appended. (The E6 Debug journal hooks here.)</remarks>
bool append_entry(CGame& game, int viewer_h, const hb::net::entity_entry& entry, char key)
{
	hb::net::entity_entry_bytes bytes;
	const std::size_t size = hb::net::encode_entity_entry(entry, bytes);
	if (size == 0)
	{
		static uint32_t s_last_drop_ms = 0;
		if (log_due(s_last_drop_ms))
			hb::logger::log("entity_stream: entry dropped, not valid on the wire: op={} id={} dir={}",
				static_cast<int>(entry.op), entry.object_id, static_cast<int>(entry.dir));
		return false;
	}

	auto& socket = *game.m_client_list[viewer_h]->m_socket;
	if (!socket.has_open_batch()) game.m_entity_batch_dirty.push_back(viewer_h);
	// A failure here is the close of the full PREVIOUS batch (the cap), and this entry still goes into a new one, so it
	// is placed. The entries lost with that batch keep their bits: the send only fails when the queue is full or the
	// socket is dead, which ends the client.
	log_send_failure(viewer_h, socket.append_batch_entry(shared_net::MsgId::EntityUpdates,
		std::span<const std::uint8_t>(bytes.data(), size), hb::net::entity_updates_max_bytes, key));
	return true;
}

/// <summary>The appear: a stop entry with the whole body.</summary>
/// <remarks>Stop, not the appear op, so the client takes the corpse flag from the body (the appear op places the entity alive).</remarks>
bool append_appear(CGame& game, int viewer_h, const subject_view& who, const shared_body& body, bool dead, char key)
{
	auto entry = make_entry(entity_op::stop, who.kind, who.id, who.dir, who.x, who.y, {});
	attach_body(game, entry, who, body, viewer_h, dead);
	return append_entry(game, viewer_h, entry, key);
}

/// <summary>A leave for the id, if the viewer knows it; the bit is cleared.</summary>
void forget(CGame& game, int viewer_h, CClient& viewer, std::uint16_t id, char key)
{
	if (!viewer.m_known_entities.test(id)) return;
	hb::net::entity_entry entry;
	entry.op = entity_op::leave;
	entry.kind = kind_of(id);
	entry.object_id = id;
	append_entry(game, viewer_h, entry, key);
	viewer.m_known_entities.reset(id);
}

// Where the viewer stands with the subject after the one decision of reconcile.
enum class standing
{
	unknown, // not known, and not to be: nothing sent
	known,   // known and still visible (the viewer's own player always)
	left,    // was known, is no longer visible: the leave is sent and the bit cleared
	entered, // visible and not known: the caller sends the body and sets the bit once it is appended
};

/// <summary>Admits a subject only to an init-complete viewer (one whose window init data has set up); a leave goes to any knower.</summary>
standing settle(CGame& game, int viewer_h, CClient& viewer, const subject_view& who, char key)
{
	if (is_self(who, viewer_h)) return standing::known;
	const bool known = viewer.m_known_entities.test(who.id);
	const bool visible = visible_to(who, viewer, viewer_h);
	if (known)
	{
		if (visible) return standing::known;
		forget(game, viewer_h, viewer, who.id, key);
		return standing::left;
	}
	return (visible && viewer.m_is_init_complete) ? standing::entered : standing::unknown;
}

/// <summary>Reconcile for a subject that exists.</summary>
/// <remarks>Returns whether it was known before.</remarks>
bool reconcile_one(CGame& game, int viewer_h, CClient& viewer, const subject_view& who, char key)
{
	switch (settle(game, viewer_h, viewer, who, key))
	{
	case standing::entered:
		if (append_appear(game, viewer_h, who, make_body(game, who), who.killed, key))
			viewer.m_known_entities.set(who.id);
		return false;
	case standing::unknown:
		return false;
	default:
		return true;
	}
}

void publish_entity(CGame& game, action::entity_ref subject, entity_op::type op, const entity_event& event, bool to_owner)
{
	const auto who = view_of(game, subject);
	if (!who) return;

	const auto shared = make_entry(op, who->kind, who->id, who->dir, who->x, who->y, event);
	std::optional<shared_body> body;
	const auto body_of = [&]() -> const shared_body&
	{
		if (!body) body = make_body(game, *who);
		return *body;
	};
	const char key = next_key();
	// The corpse flag rides a state (the 3.82 rule); an appear or a move body places the entity alive.
	const bool entry_dead = (op == entity_op::state) && who->killed;

	for_each_client(game, [&](int viewer_h, CClient& viewer)
	{
		if (is_self(*who, viewer_h))
		{
			// The owner never gets its own motion; a GM watching it does (HH-0679)
			if (!viewer.m_is_init_complete || (!to_owner && !hb::server::spectate::has_spectators(viewer))) return;
			auto entry = shared;
			if (hb::net::entity_op_needs_body(op)) attach_body(game, entry, *who, body_of(), viewer_h, entry_dead);
			if (to_owner)
				append_entry(game, viewer_h, entry, key);
			else
				hb::server::spectate::mirror_self_entry(game, viewer_h, entry, key);
			return;
		}
		if (op == entity_op::leave)
		{
			forget(game, viewer_h, viewer, who->id, key);
			return;
		}

		auto entry = shared;
		switch (settle(game, viewer_h, viewer, *who, key))
		{
		case standing::unknown:
		case standing::left:
			return;
		case standing::known:
			// An appear to a knower refreshes the body (a crop's grown frame, item_manager)
			if (hb::net::entity_op_needs_body(op)) attach_body(game, entry, *who, body_of(), viewer_h, entry_dead);
			append_entry(game, viewer_h, entry, key);
			return;
		case standing::entered:
			break;
		}

		// The viewer has just gained the subject. A dying subject appears as a corpse and the dying entry is dropped;
		// a state is the appear itself (the client finds a state only by a held id, so it cannot place one); an op
		// that can carry the body carries it (an entity walking in slides in at the edge); any other op follows an
		// appear without one.
		bool placed = false;
		if ((op == entity_op::dying) || (op == entity_op::appear) || (op == entity_op::state))
		{
			placed = append_appear(game, viewer_h, *who, body_of(), (op == entity_op::dying) || who->killed, key);
		}
		else if (!hb::net::entity_op_forbids_body(op))
		{
			attach_body(game, entry, *who, body_of(), viewer_h, who->killed);
			placed = append_entry(game, viewer_h, entry, key);
		}
		else
		{
			placed = append_appear(game, viewer_h, *who, body_of(), who->killed, key);
			if (placed) append_entry(game, viewer_h, entry, key);
		}
		if (placed) viewer.m_known_entities.set(who->id);
	});
}

} // namespace

void publish(CGame& game, action::entity_ref subject, const entity_event& event)
{
	const auto op = op_for(event.msg_type);
	if (!op)
	{
		static uint32_t s_last_no_op_ms = 0;
		if (log_due(s_last_no_op_ms))
			hb::logger::log("entity_stream: event dropped, no entry op: owner={} type={} msgType={}", subject.handle,
				static_cast<int>(subject.owner_type), event.msg_type);
		return;
	}
	publish_entity(game, subject, *op, event, (subject.owner_type == owner_class::Player) && owner_receives(*op));
}

/// <summary>Reconciles one viewer against one subject, whether or not the subject still exists; returns whether the viewer knew it before.</summary>
/// <remarks>No caller yet: reconcile_subject and reconcile_viewer cover today's triggers. Kept for single-pair triggers, e.g. spell invisibility if it becomes an interest test (HH-0248 Q1).</remarks>
bool reconcile(CGame& game, int viewer_h, action::entity_ref subject)
{
	CClient* viewer = game.m_client_list[viewer_h];
	if (viewer == nullptr) return false;
	const char key = next_key();
	if (const auto who = view_of(game, subject)) return reconcile_one(game, viewer_h, *viewer, *who, key);

	const std::uint16_t id = wire_id(subject);
	const bool was_known = viewer->m_known_entities.test(id);
	forget(game, viewer_h, *viewer, id, key);
	return was_known;
}

void reconcile_subject(CGame& game, action::entity_ref subject)
{
	const auto who = view_of(game, subject);
	const std::uint16_t id = wire_id(subject);
	const char key = next_key();
	for_each_client(game, [&](int viewer_h, CClient& viewer)
	{
		if (who)
			reconcile_one(game, viewer_h, viewer, *who, key);
		else
			forget(game, viewer_h, viewer, id, key);
	});
}

void reconcile_viewer(CGame& game, int viewer_h)
{
	CClient* viewer = game.m_client_list[viewer_h];
	if ((viewer == nullptr) || !viewer->m_is_init_complete) return;
	const char key = next_key();

	viewer->m_known_entities.for_each([&](std::uint16_t id)
	{
		if (const auto who = view_of(game, ref_of(id)))
			reconcile_one(game, viewer_h, *viewer, *who, key);
		else
			forget(game, viewer_h, *viewer, id, key);
	});

	if ((viewer->m_map_index < 0) || (viewer->m_map_index >= hb::server::config::MaxMaps)) return;
	const CMap* map = game.m_map_list[viewer->m_map_index];
	if ((map == nullptr) || (map->m_tile == nullptr)) return;
	const int x_first = std::max(0, viewer->m_x - view::RangeX);
	const int x_last = std::min(map->m_size_x - 1, viewer->m_x + view::RangeX);
	const int y_first = std::max(0, viewer->m_y - view::CenterY);
	const int y_last = std::min(map->m_size_y - 1, viewer->m_y + view::CenterY);
	const auto reconcile_owner = [&](short owner_h, char owner_type)
	{
		if (owner_h == 0) return;
		if (const auto who = view_of(game, {owner_h, owner_type})) reconcile_one(game, viewer_h, *viewer, *who, key);
	};
	for (int y = y_first; y <= y_last; y++)
	{
		for (int x = x_first; x <= x_last; x++)
		{
			const CTile& tile = map->m_tile[x + y * map->m_size_x];
			reconcile_owner(tile.m_owner, tile.m_owner_class);
			reconcile_owner(tile.m_dead_owner, tile.m_dead_owner_class);
		}
	}

	// The grid holds one owner a tile, so a player whose tile was overwritten (stacked on another) is named by no tile.
	// Players on this map are also found by their stored position (HH-0290); reconcile_one tests the view range.
	for_each_client(game, [&](int subject_h, CClient& subject)
	{
		if ((subject_h == viewer_h) || (subject.m_map_index != viewer->m_map_index) || !subject.m_is_init_complete) return;
		const action::entity_ref ref{static_cast<short>(subject_h), owner_class::Player};
		if (viewer->m_known_entities.test(wire_id(ref))) return;
		if (const auto who = view_of(game, ref)) reconcile_one(game, viewer_h, *viewer, *who, key);
	});
}

void mark_known(CClient& viewer, int viewer_h, action::entity_ref subject)
{
	if ((subject.owner_type == owner_class::Player) && (subject.handle == viewer_h)) return;
	viewer.m_known_entities.set(wire_id(subject));
}

void flush(CGame& game)
{
	for (const int viewer_h : game.m_entity_batch_dirty)
	{
		// The handle may have been deleted, or reused by a new client with no batch, since it was listed
		const CClient* viewer = game.m_client_list[viewer_h];
		if ((viewer == nullptr) || (viewer->m_socket == nullptr)) continue;
		log_send_failure(viewer_h, viewer->m_socket->close_batch());
	}
	game.m_entity_batch_dirty.clear();
}

} // namespace hb::server::entity_stream

namespace hb::server::entity_stream
{

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;

void send_event_to_near_client_type_a(CGame& game, short owner_h, char owner_type, uint16_t msg_type, int v1, short v2, short v3)
{
	hb::server::entity_stream::publish(game, {owner_h, owner_type}, {msg_type, v1, v2, v3});
}

void flush_entity_batches(CGame& game)
{
	hb::server::entity_stream::flush(game);
}

void send_event_to_near_client_type_b(CGame& game, uint32_t msg_id, uint16_t msg_type, char map_index, short sX, short sY, short v1, short v2, short v3, short v4)
{
	int ret, short_cut_index;
	bool flag;

	if (game.m_client_shortcut[0] == 0) return;

	bool has_nearby_clients = false;
	short_cut_index = 0;
	while (game.m_client_shortcut[short_cut_index] != 0) {
		int i = game.m_client_shortcut[short_cut_index];
		if ((game.m_client_list[i] != 0) &&
			(game.m_client_list[i]->m_map_index == map_index) &&
			(game.m_client_list[i]->m_x >= sX - hb::shared::view::CenterX) &&
			(game.m_client_list[i]->m_x <= sX + hb::shared::view::CenterX) &&
			(game.m_client_list[i]->m_y >= sY - (hb::shared::view::CenterY + 1)) &&
			(game.m_client_list[i]->m_y <= sY + (hb::shared::view::CenterY + 1))) {
			has_nearby_clients = true;
			break;
		}
		short_cut_index++;
	}

	// TEMPORARILY DISABLED FOR TESTING - Early exit if no clients in range
	if (false && !has_nearby_clients) return;

	hb::net::PacketEventNearTypeBShort pkt{};
	pkt.header.msg_id = msg_id;
	pkt.header.msg_type = msg_type;
	pkt.x = sX;
	pkt.y = sY;
	pkt.v1 = v1;
	pkt.v2 = v2;
	pkt.v3 = v3;
	pkt.v4 = v4;

	flag = true;
	short_cut_index = 0;
	while (flag) {
		int i = game.m_client_shortcut[short_cut_index];
		short_cut_index++;
		if (i == 0) flag = false;

		if ((flag) && (game.m_client_list[i] != 0)) {
			if ((game.m_client_list[i]->m_map_index == map_index) &&
				(game.m_client_list[i]->m_x >= sX - hb::shared::view::CenterX) &&
				(game.m_client_list[i]->m_x <= sX + hb::shared::view::CenterX) &&
				(game.m_client_list[i]->m_y >= sY - (hb::shared::view::CenterY + 1)) &&
				(game.m_client_list[i]->m_y <= sY + (hb::shared::view::CenterY + 1))) {

				ret = game.m_client_list[i]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
			}
		}
	}
}

void send_magic_effect_event(CGame& game, char map_index, short sX, short sY, short dX, short dY, short effect_type, short caster_type)
{
	hb::net::PacketEventMagicEffect pkt{};
	pkt.header.msg_id = MsgId::EventCommon;
	pkt.header.msg_type = CommonEvent::Magic;
	pkt.x = sX;
	pkt.y = sY;
	pkt.dest_x = dX;
	pkt.dest_y = dY;
	pkt.effect_type = effect_type;
	pkt.caster_type = caster_type;

	for (int short_cut_index = 0; game.m_client_shortcut[short_cut_index] != 0; short_cut_index++) {
		const int i = game.m_client_shortcut[short_cut_index];
		if ((game.m_client_list[i] != 0) &&
			(game.m_client_list[i]->m_map_index == map_index) &&
			(game.m_client_list[i]->m_x >= sX - hb::shared::view::CenterX) &&
			(game.m_client_list[i]->m_x <= sX + hb::shared::view::CenterX) &&
			(game.m_client_list[i]->m_y >= sY - (hb::shared::view::CenterY + 1)) &&
			(game.m_client_list[i]->m_y <= sY + (hb::shared::view::CenterY + 1))) {
			game.m_client_list[i]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		}
	}
}

void send_event_to_near_client_type_b(CGame& game, uint32_t msg_id, uint16_t msg_type, char map_index, short sX, short sY, short v1, short v2, short v3, uint32_t v4)
{
	int ret, short_cut_index;
	bool flag;

	hb::net::PacketEventNearTypeBDword pkt{};
	pkt.header.msg_id = msg_id;
	pkt.header.msg_type = msg_type;
	pkt.x = sX;
	pkt.y = sY;
	pkt.v1 = v1;
	pkt.v2 = v2;
	pkt.v3 = v3;
	pkt.v4 = v4;

	flag = true;
	short_cut_index = 0;
	while (flag) {
		int i = game.m_client_shortcut[short_cut_index];
		short_cut_index++;
		if (i == 0) flag = false;

		if ((flag) && (game.m_client_list[i] != 0)) {
			if ((game.m_client_list[i]->m_map_index == map_index) &&
				(game.m_client_list[i]->m_x >= sX - hb::shared::view::CenterX) &&
				(game.m_client_list[i]->m_x <= sX + hb::shared::view::CenterX) &&
				(game.m_client_list[i]->m_y >= sY - (hb::shared::view::CenterY + 1)) &&
				(game.m_client_list[i]->m_y <= sY + (hb::shared::view::CenterY + 1))) {

				ret = game.m_client_list[i]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
			}
		}
	}
}

void send_ground_item_event(CGame& game, uint16_t msg_type, char map_index, short sX, short sY, const CItem* item)
{
	int short_cut_index;
	bool flag;

	hb::net::PacketEventGroundItem pkt{};
	pkt.header.msg_id = MsgId::EventCommon;
	pkt.header.msg_type = msg_type;
	pkt.x = sX;
	pkt.y = sY;

	if (item != nullptr)
	{
		pkt.item_id = item->m_id_num;
		pkt.count = CItem::count_to_v2(item->m_instance.count);
		pkt.item_color = item->m_instance.item_color;
		pkt.touch_effect_type = item->m_instance.touch_effect_type;
		pkt.touch_effect_value1 = item->m_instance.touch_effect_value1;
		pkt.touch_effect_value2 = item->m_instance.touch_effect_value2;
		pkt.touch_effect_value3 = item->m_instance.touch_effect_value3;
		pkt.special_effect_value1 = item->m_instance.special_effect_value1;
		pkt.special_effect_value2 = item->m_instance.special_effect_value2;
		pkt.special_effect_value3 = item->m_instance.special_effect_value3;
		pkt.cur_durability = item->m_instance.cur_durability;
		item->copy_attributes_to(pkt);
	}

	flag = true;
	short_cut_index = 0;
	while (flag)
	{
		int i = game.m_client_shortcut[short_cut_index];
		short_cut_index++;
		if (i == 0) flag = false;

		if ((flag) && (game.m_client_list[i] != 0))
		{
			if (hb::server::entity_stream::holds_tile(*game.m_client_list[i], map_index, sX, sY))
			{
				game.m_client_list[i]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
			}
		}
	}
}

void send_dynamic_object_event(CGame& game, uint16_t msg_type, char map_index, short sX, short sY, short type, short index)
{
	hb::net::PacketEventDynamicObject pkt{};
	pkt.header.msg_id = MsgId::DynamicObject;
	pkt.header.msg_type = msg_type;
	pkt.x = sX;
	pkt.y = sY;
	pkt.object_id = static_cast<uint16_t>(index);
	pkt.type = type;

	int short_cut_index = 0;
	while (game.m_client_shortcut[short_cut_index] != 0)
	{
		const int i = game.m_client_shortcut[short_cut_index];
		short_cut_index++;
		if ((game.m_client_list[i] != 0) && hb::server::entity_stream::holds_tile(*game.m_client_list[i], map_index, sX, sY))
		{
			game.m_client_list[i]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		}
	}
}

} // namespace hb::server::entity_stream
