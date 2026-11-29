#pragma once

#include "packet/packet_request.h"
#include "action_id.h"
#include "common_types.h"
#include "net_messages.h"

namespace hb::net {

/// <summary>Builds a protocol 5 CommandCommon request of any request struct with its header filled; the caller sets the fields.</summary>
/// <tags>command common, request, header, protocol 5</tags>
/// <remarks>request_type is one of the packet_request.h structs whose first member is the PacketHeader. The header-only sub-types use PacketRequestHeaderOnly.</remarks>
template <typename request_type>
inline request_type make_common_request(uint16_t command)
{
	request_type pkt{};
	pkt.header.msg_id = hb::shared::net::MsgId::CommandCommon;
	pkt.header.msg_type = command;
	return pkt;
}

/// <summary>Builds a CommandCommon packet without text; fills the header, player position and timestamp.</summary>
inline PacketCommandCommonWithTime make_common_command(
	uint16_t command, int16_t player_x, int16_t player_y, uint8_t dir = 0)
{
	PacketCommandCommonWithTime pkt{};
	pkt.base.header.msg_id = hb::shared::net::MsgId::CommandCommon;
	pkt.base.header.msg_type = command;
	pkt.base.x = player_x;
	pkt.base.y = player_y;
	pkt.base.dir = dir;
	pkt.time_ms = GameClock::get_time_ms();
	return pkt;
}

/// <summary>Builds a CommandCommon packet with text; fills the header and player position.</summary>
inline PacketCommandCommonWithString make_common_command_str(
	uint16_t command, int16_t player_x, int16_t player_y, uint8_t dir = 0)
{
	PacketCommandCommonWithString pkt{};
	pkt.base.header.msg_id = hb::shared::net::MsgId::CommandCommon;
	pkt.base.header.msg_type = command;
	pkt.base.x = player_x;
	pkt.base.y = player_y;
	pkt.base.dir = dir;
	return pkt;
}

/// <summary>Fills the part every CommandMotion request shares: the action, the request's seq, the player's tile and the timestamp.</summary>
inline PacketCommandMotionBase make_motion_base(
	uint16_t command, uint16_t seq, int16_t player_x, int16_t player_y, uint8_t dir)
{
	PacketCommandMotionBase base{};
	base.header.msg_id = hb::shared::net::MsgId::CommandMotion;
	base.header.msg_type = command;
	base.seq = seq;
	base.x = player_x;
	base.y = player_y;
	base.dir = dir;
	base.time_ms = GameClock::get_time_ms();
	return base;
}

/// <summary>Builds a motion packet without a payload (stop, move, run, damagemove, getitem).</summary>
inline PacketCommandMotion make_motion(
	uint16_t command, uint16_t seq, int16_t player_x, int16_t player_y, uint8_t dir)
{
	PacketCommandMotion pkt{};
	pkt.base = make_motion_base(command, seq, player_x, player_y, dir);
	return pkt;
}

/// <summary>Builds an attack or attackmove motion packet: the target tile, the attack type and the target's object id.</summary>
/// <tags>combat, attack</tags>
inline PacketCommandMotionAttack make_motion_attack(
	uint16_t command, uint16_t seq, int16_t player_x, int16_t player_y, uint8_t dir,
	int16_t target_x, int16_t target_y, int16_t attack_type, uint16_t target_id)
{
	PacketCommandMotionAttack pkt{};
	pkt.base = make_motion_base(command, seq, player_x, player_y, dir);
	pkt.target_x = target_x;
	pkt.target_y = target_y;
	pkt.attack_type = attack_type;
	pkt.target_id = target_id;
	return pkt;
}

/// <summary>Builds the cast motion packet: the spell id.</summary>
/// <tags>magic, spell cast</tags>
inline PacketCommandMotionMagic make_motion_magic(
	uint16_t seq, int16_t player_x, int16_t player_y, uint8_t dir, int16_t magic_type)
{
	PacketCommandMotionMagic pkt{};
	pkt.base = make_motion_base(hb::shared::action::Type::Magic, seq, player_x, player_y, dir);
	pkt.magic_type = magic_type;
	return pkt;
}

/// <summary>Builds the spell release packet: the tile aimed at, the raw spell id and the object under the cursor (0 = none).</summary>
/// <tags>magic, spell cast</tags>
inline PacketRequestCastMagic make_cast_magic(
	int16_t target_x, int16_t target_y, int16_t magic_type, uint16_t target_object_id)
{
	PacketRequestCastMagic pkt{};
	pkt.header.msg_id = hb::shared::net::MsgId::CommandCommon;
	pkt.header.msg_type = hb::shared::net::CommonType::Magic;
	pkt.target_x = target_x;
	pkt.target_y = target_y;
	pkt.magic_type = magic_type;
	pkt.target_object_id = target_object_id;
	return pkt;
}

} // namespace hb::net
