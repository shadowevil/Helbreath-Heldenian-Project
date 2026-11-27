#pragma once

#include "packet/packet_request.h"
#include "action_id.h"
#include "common_types.h"
#include "net_messages.h"

namespace hb::net {

// Build a CommandCommon packet (no text). Fills header, player pos, timestamp.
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

// Build a CommandCommon packet (with text). Fills header, player pos.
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

// The part every CommandMotion request shares: the action, the request's seq, the player's tile and the timestamp.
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

// Build a motion packet without a payload (stop, move, run, damagemove, getitem).
inline PacketCommandMotion make_motion(
	uint16_t command, uint16_t seq, int16_t player_x, int16_t player_y, uint8_t dir)
{
	PacketCommandMotion pkt{};
	pkt.base = make_motion_base(command, seq, player_x, player_y, dir);
	return pkt;
}

// Build an attack/attackmove motion packet: the target tile, the attack type and the target's object id.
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

// Build the cast motion packet: the spell id.
inline PacketCommandMotionMagic make_motion_magic(
	uint16_t seq, int16_t player_x, int16_t player_y, uint8_t dir, int16_t magic_type)
{
	PacketCommandMotionMagic pkt{};
	pkt.base = make_motion_base(hb::shared::action::Type::Magic, seq, player_x, player_y, dir);
	pkt.magic_type = magic_type;
	return pkt;
}

// Build the spell release: the tile aimed at, the spell id (raw) and the object under the cursor (0 = none).
inline PacketCommandCastMagic make_cast_magic(int16_t player_x, int16_t player_y,
	int16_t target_x, int16_t target_y, int16_t magic_type, uint16_t target_object_id)
{
	PacketCommandCastMagic pkt{};
	pkt.base.header.msg_id = hb::shared::net::MsgId::CommandCommon;
	pkt.base.header.msg_type = hb::shared::net::CommonType::Magic;
	pkt.base.x = player_x;
	pkt.base.y = player_y;
	pkt.target_x = target_x;
	pkt.target_y = target_y;
	pkt.magic_type = magic_type;
	pkt.target_object_id = target_object_id;
	return pkt;
}

// Build a panning request packet.
inline PacketRequestPanning make_panning_request(uint8_t dir)
{
	PacketRequestPanning pkt{};
	pkt.header.msg_id = hb::shared::net::MsgId::RequestPanning;
	pkt.dir = dir;
	return pkt;
}

} // namespace hb::net
