#pragma once

// EntityUpdates (HH-0207 E5): the one message for every player and creature update. The server batches entries per
// client and sends the batch once per main-loop pass; the client decodes the whole frame, then applies the entries in
// order. Layout (little-endian, packed):
//
//   PacketHeader { msg_id = EntityUpdates, msg_type = entry count (1 or more) }, then the entries back to back.
//   Entry head (4 B): u8 op, u8 meta, u16 object_id (the real id, no NearbyOffset).
//     meta bits 0-3 dir (0 none, 1..8), bits 4-5 entity_kind, bit 6 has_body, bit 7 zero.
//   Then the op's parts in this order: pos (i16 x, y), attack (i8 dx, i8 dy, i16 type), magic (i16 type),
//   damage (i32 damage, u8 attacker_weapon, u8 damage_flag), then the body when has_body.
//   Only stop, move, run, get_item, state and appear may carry a body; all of them carry pos, so a body entry always
//   names its tile.

#include "packet_headers.h"
#include "net_constants.h"
#include "net_messages.h"
#include "appearance.h"
#include "player_status_data.h"
#include "entity_kind.h"
#include "object_id_range.h"
#include "game/action/action_result.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace hb {
namespace net {

	// The batch's payload cap: one 1460 B segment with the 3 B frame. A full batch is sent and a new one opens.
	constexpr std::size_t entity_updates_max_bytes = 1400;

	namespace entity_op
	{
		enum type : uint8_t
		{
			stop = 0,
			move = 1,
			run = 2,
			attack = 3,
			magic = 4,
			get_item = 5,
			damage = 6,
			damage_move = 7,
			attack_move = 8,
			dying = 9,
			state = 10,  // idle state with the whole body (3.82 NullAction)
			appear = 11, // enters view (3.82 EventLog Confirm)
			leave = 12,  // leaves view (3.82 EventLog Reject)
			count
		};
	}

	namespace entity_meta
	{
		constexpr uint8_t dir_mask = 0x0F;
		constexpr uint8_t kind_shift = 4;
		constexpr uint8_t kind_mask = 0x30;
		constexpr uint8_t has_body = 0x40;
		constexpr uint8_t reserved = 0x80;
		constexpr uint8_t max_dir = 8;
	}

	HB_PACK_BEGIN
	struct HB_PACKED EntityEntryHead
	{
		std::uint8_t op;
		std::uint8_t meta;
		std::uint16_t object_id;
	};

	struct HB_PACKED EntityPos
	{
		std::int16_t x;
		std::int16_t y;
	};

	struct HB_PACKED EntityAttack
	{
		std::int8_t target_dx;
		std::int8_t target_dy;
		std::int16_t attack_type;
	};

	struct HB_PACKED EntityMagic
	{
		std::int16_t magic_type;
	};

	struct HB_PACKED EntityDamage
	{
		std::int32_t damage;
		std::uint8_t attacker_weapon;
		std::uint8_t flags; // hb::shared::action::damage_flag
	};

	struct HB_PACKED EntityPlayerBody
	{
		std::int16_t type;
		char name[hb::shared::limits::CharNameLen];
		hb::shared::entity::PlayerAppearance appearance;
		hb::shared::entity::PlayerStatus status;
		std::uint8_t dead;
	};

	struct HB_PACKED EntityCreatureBody
	{
		std::int16_t config_id;
		char name[5];
		hb::shared::entity::EntityAppearance appearance;
		hb::shared::entity::EntityStatus status;
		std::uint8_t dead;
	};
	HB_PACK_END

	static_assert(sizeof(EntityEntryHead) == 4);
	static_assert(sizeof(EntityPos) == 4);
	static_assert(sizeof(EntityAttack) == 4);
	static_assert(sizeof(EntityMagic) == 2);
	static_assert(sizeof(EntityDamage) == 6);
	static_assert(sizeof(EntityPlayerBody) == 2 + hb::shared::limits::CharNameLen + 52 + 28 + 1);
	static_assert(sizeof(EntityCreatureBody) == 2 + 5 + 2 + 13 + 1);

	// The payload parts an op carries, in wire order.
	namespace entity_part
	{
		constexpr uint8_t pos = 0x01;
		constexpr uint8_t attack = 0x02;
		constexpr uint8_t magic = 0x04;
		constexpr uint8_t damage = 0x08;
	}

	constexpr uint8_t entity_parts_of(entity_op::type op)
	{
		switch (op)
		{
		case entity_op::stop:
		case entity_op::move:
		case entity_op::run:
		case entity_op::get_item: // the outer ring gets its body, which needs the tile
		case entity_op::state:
		case entity_op::appear:
			return entity_part::pos;
		case entity_op::attack:
			return entity_part::attack;
		case entity_op::magic:
			return entity_part::magic;
		case entity_op::damage:
			return entity_part::damage;
		case entity_op::damage_move:
		case entity_op::dying:
			return entity_part::pos | entity_part::damage;
		case entity_op::attack_move:
			return entity_part::pos | entity_part::attack;
		case entity_op::leave:
		case entity_op::count:
			break;
		}
		return 0;
	}

	/// <summary>Whether an op's entry always carries the body (state, appear); entity_op_forbids_body names the ops that never may.</summary>
	/// <tags>entity updates, body, encode</tags>
	/// <remarks>Only stop, move, run, get_item, state and appear can carry one: the client places a body entry by its real id, every other op by the offset id.</remarks>
	constexpr bool entity_op_needs_body(entity_op::type op) { return (op == entity_op::state) || (op == entity_op::appear); }
	constexpr bool entity_op_forbids_body(entity_op::type op)
	{
		switch (op)
		{
		case entity_op::stop:
		case entity_op::move:
		case entity_op::run:
		case entity_op::get_item:
		case entity_op::state:
		case entity_op::appear:
			return false;
		default:
			return true;
		}
	}

	/// <summary>Whether an id is in the range its kind names: players 1..PlayerMax-1, creatures NpcMin..NpcMax-1.</summary>
	/// <tags>entity updates, object id</tags>
	inline bool entity_kind_matches_id(hb::shared::entity_kind::type kind, std::uint16_t object_id)
	{
		if (kind == hb::shared::entity_kind::player)
			return (object_id != 0) && hb::shared::object_id::is_player_id(object_id);
		return hb::shared::object_id::IsNpcID(object_id);
	}

	/// <summary>One entry, decoded or about to be encoded; the fields the op does not carry stay zero.</summary>
	/// <tags>entity updates, entry</tags>
	struct entity_entry
	{
		entity_op::type op = entity_op::stop;
		std::uint8_t dir = 0;
		hb::shared::entity_kind::type kind = hb::shared::entity_kind::player;
		std::uint16_t object_id = 0;
		EntityPos pos{};
		EntityAttack attack{};
		EntityMagic magic{};
		EntityDamage damage{};
		bool has_body = false;
		EntityPlayerBody player_body{};     // when has_body and kind is player
		EntityCreatureBody creature_body{}; // when has_body and kind is creature
	};

	constexpr std::size_t entity_entry_max_bytes = sizeof(EntityEntryHead) + sizeof(EntityPos) + sizeof(EntityDamage) +
		sizeof(EntityAttack) + sizeof(EntityMagic) + sizeof(EntityPlayerBody);

	using entity_entry_bytes = std::array<std::uint8_t, entity_entry_max_bytes>;

	/// <summary>Writes the entry into out and returns its size, or 0 when the entry is not valid on the wire.</summary>
	/// <tags>entity updates, encode</tags>
	/// <remarks>Not valid: an unknown op, a dir past 8, an id outside its kind's range, a body missing where the op needs one or present where it forbids one.</remarks>
	inline std::size_t encode_entity_entry(const entity_entry& entry, entity_entry_bytes& out)
	{
		if ((entry.op >= entity_op::count) || (entry.dir > entity_meta::max_dir)) return 0;
		if (!entity_kind_matches_id(entry.kind, entry.object_id)) return 0;
		if (entity_op_needs_body(entry.op) && !entry.has_body) return 0;
		if (entity_op_forbids_body(entry.op) && entry.has_body) return 0;

		std::size_t used = 0;
		const auto put = [&](const void* part, std::size_t bytes)
		{
			std::memcpy(out.data() + used, part, bytes);
			used += bytes;
		};

		EntityEntryHead head{};
		head.op = entry.op;
		head.meta = static_cast<std::uint8_t>(entry.dir | (entry.kind << entity_meta::kind_shift) |
			(entry.has_body ? entity_meta::has_body : 0));
		head.object_id = entry.object_id;
		put(&head, sizeof(head));

		const uint8_t parts = entity_parts_of(entry.op);
		if (parts & entity_part::pos) put(&entry.pos, sizeof(entry.pos));
		if (parts & entity_part::attack) put(&entry.attack, sizeof(entry.attack));
		if (parts & entity_part::magic) put(&entry.magic, sizeof(entry.magic));
		if (parts & entity_part::damage) put(&entry.damage, sizeof(entry.damage));
		if (entry.has_body)
		{
			if (entry.kind == hb::shared::entity_kind::player)
				put(&entry.player_body, sizeof(entry.player_body));
			else
				put(&entry.creature_body, sizeof(entry.creature_body));
		}
		return used;
	}

	/// <summary>Why a frame was refused; a refused frame is dropped whole, with no entry of it applied.</summary>
	/// <tags>entity updates, decode, refusal</tags>
	enum class entity_updates_refusal : uint8_t
	{
		none,
		short_header,
		wrong_msg_id,
		count_zero,
		truncated,
		trailing_bytes,
		unknown_op,
		bad_dir,
		bad_kind,
		reserved_bits,
		kind_mismatch,
		body_missing,
		body_forbidden,
		bad_damage_flag,
		count
	};

	inline const char* entity_updates_refusal_name(entity_updates_refusal why)
	{
		switch (why)
		{
		case entity_updates_refusal::none: return "none";
		case entity_updates_refusal::short_header: return "short_header";
		case entity_updates_refusal::wrong_msg_id: return "wrong_msg_id";
		case entity_updates_refusal::count_zero: return "count_zero";
		case entity_updates_refusal::truncated: return "truncated";
		case entity_updates_refusal::trailing_bytes: return "trailing_bytes";
		case entity_updates_refusal::unknown_op: return "unknown_op";
		case entity_updates_refusal::bad_dir: return "bad_dir";
		case entity_updates_refusal::bad_kind: return "bad_kind";
		case entity_updates_refusal::reserved_bits: return "reserved_bits";
		case entity_updates_refusal::kind_mismatch: return "kind_mismatch";
		case entity_updates_refusal::body_missing: return "body_missing";
		case entity_updates_refusal::body_forbidden: return "body_forbidden";
		case entity_updates_refusal::bad_damage_flag: return "bad_damage_flag";
		case entity_updates_refusal::count: break;
		}
		return "unknown";
	}

	namespace detail
	{
		inline entity_updates_refusal decode_entity_updates_into(const char* data, std::size_t size, std::vector<entity_entry>& out)
		{
			if ((data == nullptr) || (size < sizeof(PacketHeader))) return entity_updates_refusal::short_header;

			PacketHeader header{};
			std::memcpy(&header, data, sizeof(header));
			if (header.msg_id != hb::shared::net::MsgId::EntityUpdates) return entity_updates_refusal::wrong_msg_id;
			if (header.msg_type == 0) return entity_updates_refusal::count_zero;

			std::size_t used = sizeof(header);
			const auto take = [&](void* part, std::size_t bytes)
			{
				if (size - used < bytes) return false;
				std::memcpy(part, data + used, bytes);
				used += bytes;
				return true;
			};

			// The count is a wire value: reserve no more entries than the frame can hold
			out.reserve(std::min<std::size_t>(header.msg_type, (size - sizeof(header)) / sizeof(EntityEntryHead)));
			for (std::uint16_t i = 0; i < header.msg_type; i++)
			{
				EntityEntryHead head{};
				if (!take(&head, sizeof(head))) return entity_updates_refusal::truncated;
				if (head.op >= entity_op::count) return entity_updates_refusal::unknown_op;
				if (head.meta & entity_meta::reserved) return entity_updates_refusal::reserved_bits;
				const std::uint8_t dir = head.meta & entity_meta::dir_mask;
				if (dir > entity_meta::max_dir) return entity_updates_refusal::bad_dir;
				const std::uint8_t kind = (head.meta & entity_meta::kind_mask) >> entity_meta::kind_shift;
				if (kind > hb::shared::entity_kind::creature) return entity_updates_refusal::bad_kind;

				entity_entry& entry = out.emplace_back();
				entry.op = static_cast<entity_op::type>(head.op);
				entry.dir = dir;
				entry.kind = static_cast<hb::shared::entity_kind::type>(kind);
				entry.object_id = head.object_id;
				entry.has_body = (head.meta & entity_meta::has_body) != 0;
				if (!entity_kind_matches_id(entry.kind, entry.object_id)) return entity_updates_refusal::kind_mismatch;
				if (entity_op_needs_body(entry.op) && !entry.has_body) return entity_updates_refusal::body_missing;
				if (entity_op_forbids_body(entry.op) && entry.has_body) return entity_updates_refusal::body_forbidden;

				const uint8_t parts = entity_parts_of(entry.op);
				if ((parts & entity_part::pos) && !take(&entry.pos, sizeof(entry.pos))) return entity_updates_refusal::truncated;
				if ((parts & entity_part::attack) && !take(&entry.attack, sizeof(entry.attack))) return entity_updates_refusal::truncated;
				if ((parts & entity_part::magic) && !take(&entry.magic, sizeof(entry.magic))) return entity_updates_refusal::truncated;
				if ((parts & entity_part::damage) && !take(&entry.damage, sizeof(entry.damage))) return entity_updates_refusal::truncated;
				if (entry.damage.flags > hb::shared::action::damage_flag::magic_failed) return entity_updates_refusal::bad_damage_flag;
				if (entry.has_body)
				{
					const bool fits = (entry.kind == hb::shared::entity_kind::player)
						? take(&entry.player_body, sizeof(entry.player_body))
						: take(&entry.creature_body, sizeof(entry.creature_body));
					if (!fits) return entity_updates_refusal::truncated;
				}
			}
			if (used != size) return entity_updates_refusal::trailing_bytes;
			return entity_updates_refusal::none;
		}
	}

	/// <summary>Decodes a whole EntityUpdates message (header included) into out; on a refusal out is left empty.</summary>
	/// <tags>entity updates, decode</tags>
	/// <remarks>Every entry is checked before the call returns none, so a caller applies all of a frame or none of it.</remarks>
	inline entity_updates_refusal decode_entity_updates(const char* data, std::size_t size, std::vector<entity_entry>& out)
	{
		out.clear();
		const entity_updates_refusal why = detail::decode_entity_updates_into(data, size, out);
		if (why != entity_updates_refusal::none) out.clear();
		return why;
	}

} // namespace net
} // namespace hb
