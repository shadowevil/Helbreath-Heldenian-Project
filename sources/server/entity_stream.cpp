#include "entity_stream.h"
#include "game.h"
#include "client.h"
#include "entity_manager.h"
#include "combat_manager.h"
#include "object_id_range.h"
#include "packet/shared_packets.h"
#include "game/action/action_result.h"
#include "log.h"
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <span>

namespace shared_net = hb::shared::net;
namespace action_type = hb::shared::action::Type;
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

namespace
{

// The entry op of an event. The values differ from Type:: (Dying is 10 there, state is 10 here), so it is a map.
std::optional<entity_op::type> op_for(uint16_t msg_type)
{
	switch (msg_type)
	{
	case action_type::stop: return entity_op::stop;
	case action_type::Move: return entity_op::move;
	case action_type::Run: return entity_op::run;
	case action_type::Attack: return entity_op::attack;
	case action_type::Magic: return entity_op::magic;
	case action_type::GetItem: return entity_op::get_item;
	case action_type::Damage: return entity_op::damage;
	case action_type::DamageMove: return entity_op::damage_move;
	case action_type::AttackMove: return entity_op::attack_move;
	case action_type::Dying: return entity_op::dying;
	case action_type::NullAction: return entity_op::state;
	case shared_net::MsgType::Confirm: return entity_op::appear;
	case shared_net::MsgType::Reject: return entity_op::leave;
	default: return std::nullopt;
	}
}

// Whether a viewer gets the whole body with this op. state and appear always carry it; stop, move, run and
// get_item carry it to the outer ring only, so the client can create an entity it has not seen; the rest never do.
bool body_rides(entity_op::type op, bool is_near)
{
	switch (op)
	{
	case entity_op::state:
	case entity_op::appear:
		return true;
	case entity_op::stop:
	case entity_op::move:
	case entity_op::run:
	case entity_op::get_item:
		return !is_near;
	default:
		return false;
	}
}

// Ops that move or end an entity reach one ring further out (the buffer for the client's map window).
int viewer_range(entity_op::type op)
{
	switch (op)
	{
	case entity_op::appear:
	case entity_op::leave:
	case entity_op::move:
	case entity_op::run:
	case entity_op::attack_move:
	case entity_op::damage_move:
	case entity_op::dying:
		return view::RangeBuffer;
	default:
		return 0;
	}
}

// The owner itself hears about its own idle state, damage, death and entering view.
bool owner_receives(entity_op::type op)
{
	return (op == entity_op::state) || (op == entity_op::damage) || (op == entity_op::dying) || (op == entity_op::appear);
}

// The damage part: the server's damage sentinels leave the wire as flags.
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

// The entry every viewer shares, without the body. Attack values are the target tile, sent relative to the owner.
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

// The player body as every viewer shares it; status carries the raw one until a viewer's own is set.
hb::net::EntityPlayerBody make_player_body(CGame& game, int owner_h, bool dead)
{
	const CClient& owner = *game.m_client_list[owner_h];

	hb::net::EntityPlayerBody body{};
	body.type = owner.m_type;
	std::memcpy(body.name, owner.m_char_name, sizeof(body.name));
	body.appearance = game.build_broadcast_appearance(owner_h);
	body.status = owner.m_status;
	body.dead = dead ? 1 : 0;
	return body;
}

// The owner's status as this viewer sees it: the pk / citizenship flags and the relationship are per viewer, the
// poisoned / illusion effects are hidden from the other side, and an admin-invisible owner is flagged invisible + GM.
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

hb::net::EntityCreatureBody make_creature_body(const CGame& game, int owner_h, bool dead)
{
	const CNpc& owner = *game.m_npc_list[owner_h];

	hb::net::EntityCreatureBody body{};
	body.config_id = owner.m_npc_config_id;
	std::memcpy(body.name, owner.m_name, sizeof(body.name));
	body.appearance = owner.m_appearance;
	body.status = owner.m_status;
	body.dead = dead ? 1 : 0;
	return body;
}

// Whether the viewer is on the map and inside the view rectangle of (x, y), widened by range tiles on every side.
bool in_view(const CClient& viewer, int map_index, int x, int y, int range)
{
	return (viewer.m_map_index == map_index) &&
		(viewer.m_x >= x - view::RangeX - range) && (viewer.m_x <= x + view::RangeX + range) &&
		(viewer.m_y >= y - view::RangeY - range) && (viewer.m_y <= y + view::RangeY + range);
}

// Calls visit(viewer_h, viewer, is_near) for each client on the map within the view range of (x, y), in the order of
// the client shortcut list. Near is the inner rectangle whose entries mostly go without the body.
template <typename visitor>
void for_each_viewer(CGame& game, int map_index, int x, int y, int range, bool need_init_complete, visitor&& visit)
{
	for (int slot = 0; game.m_client_shortcut[slot] != 0; slot++)
	{
		const int viewer_h = game.m_client_shortcut[slot];
		CClient* viewer = game.m_client_list[viewer_h];
		if (viewer == nullptr) continue;
		if (need_init_complete && !viewer->m_is_init_complete) continue;
		if (!in_view(*viewer, map_index, x, y, range)) continue;

		const bool is_near = (viewer->m_x >= x - (view::CenterX - 1)) && (viewer->m_x <= x + (view::CenterX - 1)) &&
			(viewer->m_y >= y - view::CenterY) && (viewer->m_y <= y + view::CenterY);
		visit(viewer_h, *viewer, is_near);
	}
}

// Whether a throttled log line may be written now: at most one per 5 s for each last_ms.
bool log_due(uint32_t& last_ms)
{
	const uint32_t now = GameClock::GetTimeMS();
	if (now - last_ms <= 5000) return false;
	last_ms = now;
	return true;
}

// Logs a failed send of a viewer's batch.
void log_send_failure(int viewer_h, int ret)
{
	if ((ret != shared_net::socket::Event::QueueFull) && (ret != shared_net::socket::Event::SocketError) &&
		(ret != shared_net::socket::Event::SocketClosed) && (ret != shared_net::socket::Event::CriticalError))
		return;
	static uint32_t s_last_warn_ms = 0;
	if (log_due(s_last_warn_ms)) hb::logger::log("entity_stream: client={} ret={}", viewer_h, ret);
}

// A batch key, as each 3.82 event drew one: it encrypts the batch an entry opens.
char next_key()
{
	return static_cast<char>((rand() % 255) + 1);
}

// The one place an entity entry is handed to a viewer: encoded, then appended to the viewer's open batch.
// (The E6 Debug journal hooks here.)
void append_entry(CGame& game, int viewer_h, const hb::net::entity_entry& entry, char key)
{
	hb::net::entity_entry_bytes bytes;
	const std::size_t size = hb::net::encode_entity_entry(entry, bytes);
	if (size == 0)
	{
		static uint32_t s_last_drop_ms = 0;
		if (log_due(s_last_drop_ms))
			hb::logger::log("entity_stream: entry dropped, not valid on the wire: op={} id={} dir={}",
				static_cast<int>(entry.op), entry.object_id, static_cast<int>(entry.dir));
		return;
	}

	auto& socket = *game.m_client_list[viewer_h]->m_socket;
	if (!socket.has_open_batch()) game.m_entity_batch_dirty.push_back(viewer_h);
	log_send_failure(viewer_h, socket.append_batch_entry(shared_net::MsgId::EntityUpdates,
		std::span<const std::uint8_t>(bytes.data(), size), hb::net::entity_updates_max_bytes, key));
}

void publish_player(CGame& game, int owner_h, entity_op::type op, const entity_event& event, bool to_owner)
{
	const CClient* owner = game.m_client_list[owner_h];
	if (owner == nullptr) return;

	const auto shared = make_entry(op, entity_kind::player, static_cast<std::uint16_t>(owner_h), owner->m_dir,
		owner->m_x, owner->m_y, event);
	const auto body = make_player_body(game, owner_h, (op == entity_op::state) && owner->m_is_killed);
	const char key = next_key();

	for_each_viewer(game, owner->m_map_index, owner->m_x, owner->m_y, viewer_range(op), true,
		[&](int viewer_h, const CClient& viewer, bool is_near)
		{
			if (hidden_from(*owner, owner_h, viewer, viewer_h)) return;
			if (!to_owner && viewer_h == owner_h) return;

			auto entry = shared;
			entry.has_body = body_rides(op, is_near);
			if (entry.has_body)
			{
				entry.player_body = body;
				entry.player_body.status = player_status_for(game, owner_h, viewer_h);
			}
			append_entry(game, viewer_h, entry, key);
		});
}

void publish_npc(CGame& game, int owner_h, entity_op::type op, const entity_event& event)
{
	const CNpc* owner = game.m_npc_list[owner_h];
	if (owner == nullptr) return;

	const auto shared = make_entry(op, entity_kind::creature, static_cast<std::uint16_t>(owner_h + object_id::NpcMin),
		owner->m_dir, owner->m_x, owner->m_y, event);
	const auto body = make_creature_body(game, owner_h, (op == entity_op::state) && owner->m_is_killed);
	const char key = next_key();

	for_each_viewer(game, owner->m_map_index, owner->m_x, owner->m_y, viewer_range(op), false,
		[&](int viewer_h, const CClient&, bool is_near)
		{
			auto entry = shared;
			entry.has_body = body_rides(op, is_near);
			if (entry.has_body)
			{
				entry.creature_body = body;
				entry.creature_body.status.relationship = game.m_entity_manager->get_npc_relationship(owner_h, viewer_h);
			}
			append_entry(game, viewer_h, entry, key);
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
	if (subject.owner_type == owner_class::Player)
		publish_player(game, subject.handle, *op, event, owner_receives(*op));
	else
		publish_npc(game, subject.handle, *op, event);
}

void reintroduce_player(CGame& game, int owner_h)
{
	publish_player(game, owner_h, entity_op::appear, {}, false);
	publish_player(game, owner_h, entity_op::state, {}, true);
}

void send_full_object(CGame& game, int viewer_h, action::entity_ref subject)
{
	// Never more than publish would send this viewer: off the map, out of the widest broadcast range (the move ring, so
	// a request about an id the client has just seen at its edge still passes) or hidden, it gets nothing, as if the id
	// did not exist. 2.20's RequestFullObjectData had no such check; it is tightened on purpose (HH-0234).
	const CClient& viewer = *game.m_client_list[viewer_h];
	const int owner_h = subject.handle;
	if (subject.owner_type == owner_class::Player)
	{
		if ((owner_h == 0) || (owner_h >= hb::server::config::MaxClients)) return;
		const CClient* owner = game.m_client_list[owner_h];
		if (owner == nullptr) return;
		if (!in_view(viewer, owner->m_map_index, owner->m_x, owner->m_y, view::RangeBuffer)) return;
		if (hidden_from(*owner, owner_h, viewer, viewer_h)) return;

		auto entry = make_entry(entity_op::stop, entity_kind::player, static_cast<std::uint16_t>(owner_h), owner->m_dir,
			owner->m_x, owner->m_y, {});
		entry.has_body = true;
		entry.player_body = make_player_body(game, owner_h, owner->m_is_killed);
		entry.player_body.status = player_status_for(game, owner_h, viewer_h);
		append_entry(game, viewer_h, entry, next_key());
		return;
	}

	if ((owner_h <= 0) || (owner_h >= hb::server::config::MaxNpcs)) return;
	const CNpc* owner = game.m_npc_list[owner_h];
	if (owner == nullptr) return;
	if (!in_view(viewer, owner->m_map_index, owner->m_x, owner->m_y, view::RangeBuffer)) return;

	auto entry = make_entry(entity_op::stop, entity_kind::creature, static_cast<std::uint16_t>(owner_h + object_id::NpcMin),
		owner->m_dir, owner->m_x, owner->m_y, {});
	entry.has_body = true;
	entry.creature_body = make_creature_body(game, owner_h, owner->m_is_killed);
	entry.creature_body.status.relationship = game.m_entity_manager->get_npc_relationship(owner_h, viewer_h);
	append_entry(game, viewer_h, entry, next_key());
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
