#include "entity_stream.h"
#include "game.h"
#include "client.h"
#include "entity_manager.h"
#include "combat_manager.h"
#include "object_id_range.h"
#include "packet/shared_packets.h"
#include "log.h"
#include <cstddef>
#include <cstdlib>
#include <cstring>

namespace shared_net = hb::shared::net;
namespace action_type = hb::shared::action::Type;
namespace owner_class = hb::shared::owner_class;
namespace view = hb::shared::view;
namespace object_id = hb::shared::object_id;

namespace hb::server::entity_stream
{

namespace
{

// Which of the five packet layouts a viewer gets.
enum class form
{
	full,     // PacketEventMotionPlayer / Npc: the whole body, so the client can create the entity
	attack,
	shorter,
	move,
	dir_only,
};

// A player's event, by msg_type. Near viewers get a direction-only packet where far ones get the full body.
form player_form(uint16_t msg_type, bool is_near)
{
	switch (msg_type)
	{
	case shared_net::MsgType::Confirm:
	case shared_net::MsgType::Reject:
	case action_type::NullAction:
		return form::full;
	case action_type::Attack:
	case action_type::AttackMove:
		return form::attack;
	case action_type::Magic:
	case action_type::Damage:
	case action_type::DamageMove:
		return form::shorter;
	case action_type::Dying:
		return form::move;
	default:
		return is_near ? form::dir_only : form::full;
	}
}

// An NPC's event. Near stop, Move and Run carry the full body too (the 3.82 desync guard).
form npc_form(uint16_t msg_type, bool is_near)
{
	switch (msg_type)
	{
	case shared_net::MsgType::Confirm:
	case shared_net::MsgType::Reject:
	case action_type::NullAction:
	case action_type::stop:
	case action_type::Move:
	case action_type::Run:
		return form::full;
	case action_type::Dying:
		return form::move;
	case action_type::Damage:
	case action_type::DamageMove:
		return form::shorter;
	case action_type::Attack:
	case action_type::AttackMove:
		return form::attack;
	default:
		return is_near ? form::dir_only : form::full;
	}
}

// The four short layouts of one event; the full body is built apart (it differs for players and NPCs).
struct short_packets
{
	hb::net::PacketEventMotionShort shorter{};
	hb::net::PacketEventMotionMove move{};
	hb::net::PacketEventMotionAttack attack{};
	hb::net::PacketEventMotionDirOnly dir_only{};
};

short_packets make_short_packets(const entity_event& event, uint16_t near_id, uint8_t dir, short x, short y)
{
	short_packets packets;

	packets.shorter.header.msg_id = event.msg_id;
	packets.shorter.header.msg_type = event.msg_type;
	packets.shorter.object_id = near_id;
	packets.shorter.dir = dir;
	packets.shorter.v1 = static_cast<std::int32_t>(event.v1);
	packets.shorter.v2 = static_cast<std::uint8_t>(event.v2);

	packets.move.header.msg_id = event.msg_id;
	packets.move.header.msg_type = event.msg_type;
	packets.move.object_id = near_id;
	packets.move.dir = dir;
	packets.move.v1 = static_cast<std::int32_t>(event.v1);
	packets.move.v2 = static_cast<std::uint8_t>(event.v2);
	packets.move.x = x;
	packets.move.y = y;

	packets.attack.header.msg_id = event.msg_id;
	packets.attack.header.msg_type = event.msg_type;
	packets.attack.object_id = near_id;
	packets.attack.dir = dir;
	packets.attack.v1 = static_cast<std::int8_t>(event.v1 - x);
	packets.attack.v2 = static_cast<std::int8_t>(event.v2 - y);
	packets.attack.v3 = static_cast<std::int16_t>(event.v3);

	packets.dir_only.header.msg_id = event.msg_id;
	packets.dir_only.header.msg_type = event.msg_type;
	packets.dir_only.object_id = near_id;
	packets.dir_only.dir = dir;

	return packets;
}

// The full player body as every viewer shares it; status carries the raw one until a viewer's own is set.
hb::net::PacketEventMotionPlayer make_player_full(CGame& game, int owner_h, uint32_t msg_id, uint16_t msg_type, bool dead)
{
	const CClient& owner = *game.m_client_list[owner_h];

	hb::net::PacketEventMotionPlayer packet{};
	packet.header.msg_id = msg_id;
	packet.header.msg_type = msg_type;
	packet.object_id = static_cast<std::uint16_t>(owner_h);
	packet.x = owner.m_x;
	packet.y = owner.m_y;
	packet.type = owner.m_type;
	packet.dir = static_cast<std::uint8_t>(owner.m_dir);
	std::memcpy(packet.name, owner.m_char_name, sizeof(packet.name));
	packet.appearance = game.build_broadcast_appearance(owner_h);
	packet.status = owner.m_status;
	packet.loc = dead ? 1 : 0;
	return packet;
}

// Admin invisibility: a viewer of the same or a lower admin level does not see the player at all (the player still
// sees itself).
bool hidden_from(const CClient& owner, int owner_h, const CClient& viewer, int viewer_h)
{
	return owner.m_is_admin_invisible && (viewer_h != owner_h) && (viewer.m_admin_level <= owner.m_admin_level);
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

hb::net::PacketEventMotionNpc make_npc_full(CGame& game, int owner_h, uint32_t msg_id, uint16_t msg_type, bool dead)
{
	const CNpc& owner = *game.m_npc_list[owner_h];

	hb::net::PacketEventMotionNpc packet{};
	packet.header.msg_id = msg_id;
	packet.header.msg_type = msg_type;
	packet.object_id = static_cast<std::uint16_t>(owner_h + object_id::NpcMin);
	packet.x = owner.m_x;
	packet.y = owner.m_y;
	packet.config_id = owner.m_npc_config_id;
	packet.dir = static_cast<std::uint8_t>(owner.m_dir);
	std::memcpy(packet.name, owner.m_name, sizeof(packet.name));
	packet.appearance = owner.m_appearance;
	packet.status = owner.m_status;
	packet.loc = dead ? 1 : 0;
	return packet;
}

// Events that move or end an entity reach one ring further out (the buffer for the client's map window).
int viewer_range(const entity_event& event)
{
	if ((event.msg_id == shared_net::MsgId::EventLog) || (event.msg_type == action_type::Move) ||
		(event.msg_type == action_type::Run) || (event.msg_type == action_type::AttackMove) ||
		(event.msg_type == action_type::DamageMove) || (event.msg_type == action_type::Dying))
		return view::RangeBuffer;
	return 0;
}

// Whether the viewer is on the map and inside the view rectangle of (x, y), widened by range tiles on every side.
bool in_view(const CClient& viewer, int map_index, int x, int y, int range)
{
	return (viewer.m_map_index == map_index) &&
		(viewer.m_x >= x - view::RangeX - range) && (viewer.m_x <= x + view::RangeX + range) &&
		(viewer.m_y >= y - view::RangeY - range) && (viewer.m_y <= y + view::RangeY + range);
}

// Calls visit(viewer_h, viewer, is_near) for each client on the map within the view range of (x, y), in the order of
// the client shortcut list. Near is the inner rectangle that gets the short packets.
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

// The one place an entity packet is handed to a viewer's socket.
void send_to_viewer(CGame& game, int viewer_h, const void* packet, std::size_t size, char key, const entity_event& event)
{
	const int ret = game.m_client_list[viewer_h]->m_socket->send_msg(
		reinterpret_cast<char*>(const_cast<void*>(packet)), size, key);
	if ((ret == shared_net::socket::Event::QueueFull) || (ret == shared_net::socket::Event::SocketError) ||
		(ret == shared_net::socket::Event::SocketClosed) || (ret == shared_net::socket::Event::CriticalError))
	{
		static uint32_t s_last_warn_ms = 0;
		const uint32_t now = GameClock::GetTimeMS();
		if (now - s_last_warn_ms > 5000)
		{
			hb::logger::log("entity_stream: client={} ret={} msgType=0x{:X}", viewer_h, ret, event.msg_type);
			s_last_warn_ms = now;
		}
	}
}

// Sends one of the four short layouts (every form except full).
void send_short_form(CGame& game, int viewer_h, form which, const short_packets& packets, char key, const entity_event& event)
{
	switch (which)
	{
	case form::attack:
		send_to_viewer(game, viewer_h, &packets.attack, sizeof(packets.attack), key, event);
		break;
	case form::shorter:
		send_to_viewer(game, viewer_h, &packets.shorter, sizeof(packets.shorter), key, event);
		break;
	case form::move:
		send_to_viewer(game, viewer_h, &packets.move, sizeof(packets.move), key, event);
		break;
	case form::dir_only:
		send_to_viewer(game, viewer_h, &packets.dir_only, sizeof(packets.dir_only), key, event);
		break;
	case form::full:
		break;
	}
}

void publish_player(CGame& game, int owner_h, const entity_event& event)
{
	const CClient* owner = game.m_client_list[owner_h];
	if (owner == nullptr) return;

	// The owner itself hears about its own idle state, damage, death and a confirm.
	bool owner_receives = false;
	switch (event.msg_type)
	{
	case action_type::NullAction:
	case action_type::Damage:
	case action_type::Dying:
	case shared_net::MsgType::Confirm:
		owner_receives = true;
		break;
	default:
		break;
	}

	const auto full = make_player_full(game, owner_h, event.msg_id, event.msg_type,
		(event.msg_type == action_type::NullAction) && owner->m_is_killed);
	const auto packets = make_short_packets(event, static_cast<uint16_t>(owner_h + object_id::NearbyOffset),
		static_cast<uint8_t>(owner->m_dir), owner->m_x, owner->m_y);
	const char key = static_cast<char>((rand() % 255) + 1);

	for_each_viewer(game, owner->m_map_index, owner->m_x, owner->m_y, viewer_range(event), true,
		[&](int viewer_h, const CClient& viewer, bool is_near)
		{
			if (hidden_from(*owner, owner_h, viewer, viewer_h)) return;
			if (!owner_receives && viewer_h == owner_h) return;

			const form which = player_form(event.msg_type, is_near);
			if (which == form::full)
			{
				auto packet = full;
				packet.status = player_status_for(game, owner_h, viewer_h);
				send_to_viewer(game, viewer_h, &packet, sizeof(packet), key, event);
			}
			else
				send_short_form(game, viewer_h, which, packets, key, event);
		});
}

void publish_npc(CGame& game, int owner_h, const entity_event& event)
{
	const CNpc* owner = game.m_npc_list[owner_h];
	if (owner == nullptr) return;

	const auto full = make_npc_full(game, owner_h, event.msg_id, event.msg_type,
		(event.msg_type == action_type::NullAction) && owner->m_is_killed);
	const auto packets = make_short_packets(event, static_cast<uint16_t>(owner_h + object_id::NpcMin + object_id::NearbyOffset),
		static_cast<uint8_t>(owner->m_dir), owner->m_x, owner->m_y);
	const char key = static_cast<char>((rand() % 255) + 1);

	for_each_viewer(game, owner->m_map_index, owner->m_x, owner->m_y, viewer_range(event), false,
		[&](int viewer_h, const CClient&, bool is_near)
		{
			const form which = npc_form(event.msg_type, is_near);
			if (which == form::full)
			{
				auto packet = full;
				packet.status.relationship = game.m_entity_manager->get_npc_relationship(owner_h, viewer_h);
				send_to_viewer(game, viewer_h, &packet, sizeof(packet), key, event);
			}
			else
				send_short_form(game, viewer_h, which, packets, key, event);
		});
}

} // namespace

void publish(CGame& game, action::entity_ref subject, const entity_event& event)
{
	if (subject.owner_type == owner_class::Player)
		publish_player(game, subject.handle, event);
	else
		publish_npc(game, subject.handle, event);
}

std::optional<int> send_full_object(CGame& game, int viewer_h, action::entity_ref subject)
{
	// Never more than publish would send this viewer: off the map, out of the widest broadcast range (the move ring, so
	// a request about an id the client has just seen at its edge still passes) or hidden, it gets nothing, as if the id
	// did not exist. 2.20's RequestFullObjectData had no such check; it is tightened on purpose (HH-0234).
	const CClient& viewer = *game.m_client_list[viewer_h];
	if (subject.owner_type == owner_class::Player)
	{
		const int owner_h = subject.handle;
		if ((owner_h == 0) || (owner_h >= hb::server::config::MaxClients)) return std::nullopt;
		const CClient* owner = game.m_client_list[owner_h];
		if (owner == nullptr) return std::nullopt;
		if (!in_view(viewer, owner->m_map_index, owner->m_x, owner->m_y, view::RangeBuffer)) return std::nullopt;
		if (hidden_from(*owner, owner_h, viewer, viewer_h)) return std::nullopt;

		auto packet = make_player_full(game, owner_h, shared_net::MsgId::EventMotion, action_type::stop, owner->m_is_killed);
		packet.status = player_status_for(game, owner_h, viewer_h);
		return game.m_client_list[viewer_h]->m_socket->send_msg(reinterpret_cast<char*>(&packet), sizeof(packet));
	}

	const int owner_h = subject.handle;
	if ((owner_h <= 0) || (owner_h >= hb::server::config::MaxNpcs)) return std::nullopt;
	const CNpc* owner = game.m_npc_list[owner_h];
	if (owner == nullptr) return std::nullopt;
	if (!in_view(viewer, owner->m_map_index, owner->m_x, owner->m_y, view::RangeBuffer)) return std::nullopt;

	auto packet = make_npc_full(game, owner_h, shared_net::MsgId::EventMotion, action_type::stop, owner->m_is_killed);
	packet.status.relationship = game.m_entity_manager->get_npc_relationship(owner_h, viewer_h);
	return game.m_client_list[viewer_h]->m_socket->send_msg(reinterpret_cast<char*>(&packet), sizeof(packet));
}

} // namespace hb::server::entity_stream
