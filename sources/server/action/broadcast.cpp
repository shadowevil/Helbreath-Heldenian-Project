#include "broadcast.h"

#include <array>
// The server folder is not on the Visual Studio include path: its headers are reached relative to this file.
#include "../game.h"
#include "../client.h"
#include "entity/owner_class.h"
#include "game/action/action_def.h"

namespace hb::server::action
{

namespace
{
	namespace Type = hb::shared::action::Type;

	// The magic motion's second value (3.82).
	constexpr short magic_motion_v2 = 10;

	using payload_builder = motion_payload (*)(const CClient& client, const motion_request& request);

	// Attack: the target tile and the attack type.
	motion_payload attack_payload(const CClient&, const motion_request& request)
	{
		return {request.dx, request.dy, request.type};
	}

	// Magic: the target's x and the fixed 10.
	motion_payload magic_payload(const CClient&, const motion_request& request)
	{
		return {request.dx, magic_motion_v2, 0};
	}

	// DamageMove: the damage that knocked the player back.
	motion_payload damage_move_payload(const CClient& client, const motion_request&)
	{
		return {client.m_last_damage, 0, 0};
	}

	struct payload_route
	{
		int action;
		payload_builder build;
	};

	constexpr std::array<payload_route, 3> payload_routes = {{
		{ Type::Attack,     attack_payload },
		{ Type::Magic,      magic_payload },
		{ Type::DamageMove, damage_move_payload },
	}};
}

motion_payload build_motion_payload(const CClient& client, const motion_request& request)
{
	for (const payload_route& route : payload_routes)
	{
		if (route.action == request.action)
		{
			return route.build(client, request);
		}
	}
	return {};
}

void broadcast_motion(CGame& game, int client_h, int action, const motion_payload& payload)
{
	game.send_event_to_near_client_type_a(static_cast<short>(client_h), hb::shared::owner_class::Player,
		hb::shared::net::MsgId::EventMotion, static_cast<uint16_t>(action), payload.v1, payload.v2, payload.v3);
}

} // namespace hb::server::action
