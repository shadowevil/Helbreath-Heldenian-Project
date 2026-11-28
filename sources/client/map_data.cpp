// map_data.cpp: implementation of the CMapData class.
//
//////////////////////////////////////////////////////////////////////
#include "map_data.h"
#include "floating_text_manager.h"
#include "owner_type.h"
#include "object_id_range.h"
#include "direction_helpers.h"
#include "common_types.h"
#include "benchmark.h"
#include "entity_motion.h"
#include "animation/animation_data.h"
#include "claude_testing.h"
#ifdef DEF_CLAUDE_TESTING
#include "agent_journal.h"
#endif
#ifdef DEF_CLAUDE_TESTING
#include "animation/tuning.h"
#endif
#include "game/action/action_timing.h"
#include "weather_manager.h"
#include "audio_manager.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>



using namespace hb::shared::net;
namespace dynamic_object = hb::shared::dynamic_object;

using namespace hb::shared::action;
using namespace hb::client::config;
using namespace hb::shared::direction;

namespace
{
	constexpr uint32_t corpse_linger_time_ms = 1000;

	// The slide an entity was in when it left its old tile, as it stands at set_owner's time (not at the last
	// render, a frame earlier), and when it reaches (or reached) its tile centre.
	struct carried_slide
	{
		bool moving = false;
		int8_t dir = 0;
		float offset_x = 0.0f;
		float offset_y = 0.0f;
		uint32_t ends_at = 0;
	};

	// The later of two times on the wrapping 32-bit clock
	constexpr uint32_t later(uint32_t a, uint32_t b)
	{
		return static_cast<int32_t>(a - b) >= 0 ? a : b;
	}

	// The slide a vacated tile holds, advanced to `time`: the stored offset is the last render's (HH-0141)
	carried_slide carry_of(const EntityMotion& motion, uint32_t time)
	{
		if (!motion.m_is_moving)
		{
			return {};
		}
		EntityMotion slide = motion;
		slide.update(time);
		return { true, static_cast<int8_t>(slide.m_direction), slide.m_current_offset_x, slide.m_current_offset_y,
			slide.m_start_time + slide.m_duration };
	}

	// How long an entity takes to cross a tile. An NPC walks its tile in its move clip, as 3.82 drew the walk offset
	// from the clip frame (4 px a frame, Game.cpp DrawObject_OnMove); players, and every other moving action, use the
	// shared slide time the action controller paces the local player by.
	uint32_t slide_duration(short owner_type, int action, const hb::shared::entity::PlayerStatus& status)
	{
		if (action == Type::Move && !hb::shared::owner::is_player(owner_type))
		{
			const auto& clips = hb::client::animation::library::get();
			const auto& walk = clips.find(owner_type, Type::Move);
			const int frame_ms = animation_frame_time_ms(Type::Move, walk.frame_ms,
				0, false, status.frozen);
			if (frame_ms > 0)
			{
				return static_cast<uint32_t>((walk.max_frame + 1) * frame_ms);
			}
		}
		return EntityMotion::get_duration_for_action(action, status.frozen);
	}

	// The tile slide of a moving action, as set_owner started it before HH-0140 (G3 replaces it with motion clocks).
	void start_tile_slide(EntityMotion& motion, short owner_type, int action, direction dir, uint32_t time,
		const hb::shared::entity::PlayerStatus& status, const carried_slide& old)
	{
		if (action != Type::Move && action != Type::Run && action != Type::DamageMove && action != Type::AttackMove)
		{
			return;
		}
		const uint32_t duration = slide_duration(owner_type, action, status);
		if (motion.is_moving())
		{
			// Entity still interpolating previous tile: queue this move
			motion.queue_move(dir, duration);
			return;
		}
		// The slide ends where the action controller ends it (HH-0141): a step (Move, Run) one duration after the
		// old slide ends, so the drawn slide keeps the step cadence instead of falling a frame further behind on every
		// tile, and a slide that ended since the last render is caught up within this step; a knockback or a dash
		// one duration from now, whatever the old slide had left.
		// The drawn slide never lags more than 1.5 slide times behind now (steps that arrived bunched, or come faster
		// than the slide): the cap holds the lag there, so the entity settles at the server's speed rather than
		// surging on alternate steps.
		const bool chains = action == Type::Move || action == Type::Run;
		const uint32_t max_lag = duration * 3 / 2;
		uint32_t ends_at = (chains ? old.ends_at : time) + duration;
		if (static_cast<int32_t>(ends_at - time) > static_cast<int32_t>(max_lag))
		{
			ends_at = time + max_lag;
		}
		if (!old.moving || static_cast<int32_t>(ends_at - time) <= 0)
		{
			// No previous motion, or its chain already over: use standard start offset
			motion.start_move(dir, time, duration);
			return;
		}

		// Seamless tile transition. Cardinal directions (N/S/E/W) only move ONE axis: when changing from diagonal to
		// cardinal, the unused axis has a residual offset that would cause unwanted lateral movement, so only the axes
		// the new direction uses keep their offset. This may cause a small instant jump (1-3 pixels) but prevents the
		// sliding effect during cardinal movement. A reconcile glide (direction 0, EntityMotion::glide_from) keeps both:
		// its offset is a correction toward this step's origin, not a sideways drift.
		int16_t std_start_x, std_start_y;
		EntityMotion::get_direction_start_offset(dir, std_start_x, std_start_y);
		const bool keep_both = (old.dir == dir) || (old.dir == 0);
		const bool uses_x = (std_start_x != 0);
		const bool uses_y = (std_start_y != 0);
		const float new_offset_x = (keep_both || uses_x) ? (old.offset_x + static_cast<float>(std_start_x))
			: static_cast<float>(std_start_x);
		const float new_offset_y = (keep_both || uses_y) ? (old.offset_y + static_cast<float>(std_start_y))
			: static_cast<float>(std_start_y);
		motion.start_move_with_offset(dir, time, ends_at, new_offset_x, new_offset_y);
	}
}

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

CMapData::CMapData(class CGame* game)
{
	m_game = game;
	m_map_size_x = 0;
	m_map_size_y = 0;
	m_rect_x = 0;
	m_rect_y = 0;
	m_pivot_x = 0;
	m_pivot_y = 0;
	m_frame_check_time = 0;
	m_frame_adjust_time = 0;
	std::fill(std::begin(m_object_id_cache_loc_x), std::end(m_object_id_cache_loc_x), 0);
	std::fill(std::begin(m_object_id_cache_loc_y), std::end(m_object_id_cache_loc_y), 0);
	m_dynamic_object_frame_time = m_frame_time = GameClock::get_time_ms();

	// Animation clips for players and NPCs (HH-0140): the NPC frame table and PlayerAnim live in this data now.
	hb::client::animation::library::get().load("contents/animations.json");
}

void CMapData::init()
{
	int x, y;
	m_frame_check_time = GameClock::get_time_ms();
	m_frame_adjust_time = 0;
	m_pivot_x = -1;
	m_pivot_y = -1;

	for (x = 0; x < MapDataSizeX; x++)
		for (y = 0; y < MapDataSizeY; y++)
			m_data[x][y].clear();

	for (x = 0; x < hb::shared::object_id::NpcMax; x++) {
		m_object_id_cache_loc_x[x] = 0;
		m_object_id_cache_loc_y[x] = 0;
	}
#ifdef DEF_CLAUDE_TESTING
	hb::client::animation::tuning::get().forget(); // the tiles it held are gone with the map
	if (!m_pending_owners.empty())
	{
		hb::client::journal_record(hb::client::journal_channel::net_packet, "owner_pending_cleared", [&](hb::client::journal_fields& fields)
		{
			fields.add("object_id", 0).add("count", m_pending_owners.size()).add("reason", "map_init");
		});
	}
#endif
	m_pending_owners.clear(); // the ids belonged to the old map
}

bool CMapData::holds_owner(uint16_t object_id) const
{
	for (int x = 0; x < MapDataSizeX; x++)
		for (int y = 0; y < MapDataSizeY; y++)
			if ((m_data[x][y].m_object_id == object_id) || (m_data[x][y].m_dead_object_id == object_id)) return true;
	return false;
}

void CMapData::hold_pending(uint16_t object_id, pending_owner owner, [[maybe_unused]] const char* why)
{
	if ((object_id == 0) || hb::shared::object_id::IsNearbyOffset(object_id)) return;
	const bool stored = (m_pending_owners.size() < pending_owner_capacity) || m_pending_owners.contains(object_id);
#ifdef DEF_CLAUDE_TESTING
	hb::client::journal_record(hb::client::journal_channel::net_packet, stored ? "owner_pending" : "owner_pending_cleared", [&](hb::client::journal_fields& fields)
	{
		fields.add("object_id", object_id).add("type", owner.type).add("reason", stored ? why : "full");
	});
#endif
	if (stored) m_pending_owners.insert_or_assign(object_id, std::move(owner));
}

void CMapData::drop_pending(uint16_t object_id, [[maybe_unused]] const char* why)
{
	if (m_pending_owners.erase(object_id) == 0) return;
#ifdef DEF_CLAUDE_TESTING
	hb::client::journal_record(hb::client::journal_channel::net_packet, "owner_pending_cleared", [&](hb::client::journal_fields& fields)
	{
		fields.add("object_id", object_id).add("reason", why);
	});
#endif
}

bool CMapData::tile_is_free(int x, int y) const
{
	const int cx = x - m_pivot_x;
	const int cy = y - m_pivot_y;
	if ((cx < 0) || (cx >= MapDataSizeX) || (cy < 0) || (cy >= MapDataSizeY)) return false;
	return m_data[cx][cy].m_owner_type == 0;
}

void CMapData::place_pending_on_free_tiles()
{
	// set_owner changes the store (erase, eviction), so the ids are collected first
	std::vector<uint16_t> ready;
	for (const auto& [id, held] : m_pending_owners)
		if (held.server_named && tile_is_free(held.x, held.y)) ready.push_back(id);
	for (const uint16_t id : ready)
	{
		const auto it = m_pending_owners.find(id);
		if (it == m_pending_owners.end()) continue; // a placement before it took it
		const pending_owner held = it->second;
		if (!tile_is_free(held.x, held.y)) continue;
		std::string name = held.name;
		[[maybe_unused]] const bool placed = set_owner(id, held.x, held.y, held.type, held.dir, held.appearance, held.status, name, Type::stop, 0, 0, 0, 0, 0, held.npc_config_id);
#ifdef DEF_CLAUDE_TESTING
		if (placed)
		{
			hb::client::journal_record(hb::client::journal_channel::net_packet, "owner_pending_placed", [&](hb::client::journal_fields& fields)
			{
				fields.add("object_id", id).add("action", Type::stop).add("x", held.x).add("y", held.y).add("has_body", true)
					.add("reason", "player_left_tile");
			});
		}
#endif
	}
}

void CMapData::evict_owner(int x, int y, [[maybe_unused]] uint16_t object_id)
{
	CTile& tile = m_data[x][y];
	const uint16_t occupant_id = tile.m_object_id;
#ifdef DEF_CLAUDE_TESTING
	// Any count above 0 is a server that put two live owners on one tile, or a missed leave: investigate (HH-0248)
	hb::client::journal_record(hb::client::journal_channel::net_packet, "owner_evicted", [&](hb::client::journal_fields& fields)
	{
		fields.add("object_id", object_id).add("occupant_id", occupant_id).add("occupant_type", tile.m_owner_type)
			.add("x", x + m_pivot_x).add("y", y + m_pivot_y);
	});
#endif
	// The server still holds the occupant as known: it is placed again at its next update that names a tile
	hold_pending(occupant_id, { x + m_pivot_x, y + m_pivot_y, tile.m_animation.m_dir, tile.m_owner_type, tile.m_npc_config_id, tile.m_appearance, tile.m_status, tile.m_owner_name }, "evicted");
	if ((occupant_id < hb::shared::object_id::NpcMax) && (m_object_id_cache_loc_x[occupant_id] > 0))
	{
		m_object_id_cache_loc_x[occupant_id] = 0;
		m_object_id_cache_loc_y[occupant_id] = 0;
	}
	tile.m_object_id = 0;
	tile.m_owner_type = 0;
	tile.m_npc_config_id = -1;
	tile.m_owner_name.clear();
	tile.m_motion.reset();
	m_game->get_floating_text().clear(tile.m_chat_msg);
	tile.m_chat_msg = 0;
	tile.m_effect_type = 0;
}

CMapData::~CMapData()
{
}

bool CMapData::open_map_data_file(char* fn)
{
	char header[260];
	char* cp, * cpMapData;
	std::memset(header, 0, sizeof(header));
	std::ifstream file(fn, std::ios::binary);
	if (!file) return false;
	file.read(header, 256);
	decode_map_info(header);
	cpMapData = new char[m_map_size_x * m_map_size_y * 10];
	file.read(cpMapData, m_map_size_x * m_map_size_y * 10);
	cp = cpMapData;
	for (int y = 0; y < m_map_size_y; y++)
	{
		for (int x = 0; x < m_map_size_x; x++)
		{
			std::memcpy(&m_tile[x][y].m_sTileSprite, cp, sizeof(short));
			cp += 2;
			std::memcpy(&m_tile[x][y].m_sTileSpriteFrame, cp, sizeof(short));
			cp += 2;
			std::memcpy(&m_tile[x][y].m_sObjectSprite, cp, sizeof(short));
			cp += 2;
			std::memcpy(&m_tile[x][y].m_sObjectSpriteFrame, cp, sizeof(short));
			cp += 2;
			m_tile[x][y].m_bIsMoveAllowed = ((*cp) & 0x80) == 0;
			m_tile[x][y].m_bIsTeleport = ((*cp) & 0x40) != 0;
			cp += 2;
		}
	}
	delete[] cpMapData;
	return true;
}

void CMapData::decode_map_info(char* header)
{
	for (int i = 0; i < 256; i++)
		if (header[i] == 0) header[i] = ' ';

	constexpr std::string_view seps = "= ,\t\n";
	std::string_view input(header, 256);
	char read_mode = 0;

	size_t pos = input.find_first_not_of(seps);
	while (pos != std::string_view::npos)
	{
		size_t end = input.find_first_of(seps, pos);
		std::string_view token = input.substr(pos, end - pos);

		if (read_mode != 0)
		{
			// token is null-terminated within header, safe for atoi
			switch (read_mode)
			{
			case 1:
				std::from_chars(token.data(), token.data() + token.size(), m_map_size_x);
				read_mode = 0;
				break;
			case 2:
				std::from_chars(token.data(), token.data() + token.size(), m_map_size_y);
				read_mode = 0;
				break;
			}
		}
		else
		{
			if (token == "MAPSIZEX") read_mode = 1;
			if (token == "MAPSIZEY") read_mode = 2;
		}
		pos = (end == std::string_view::npos) ? end : input.find_first_not_of(seps, end);
	}
}

void CMapData::shift_map_data(direction dir)
{
	int ix, iy;
	for (iy = 0; iy < MapDataSizeY; iy++)
		for (ix = 0; ix < MapDataSizeX; ix++)
			m_tmp_data[ix][iy].clear();

	switch (dir) {
	case direction::north:
		for (ix = 0; ix < hb::shared::view::InitDataTilesX + 1; ix++)
			for (iy = 0; iy < hb::shared::view::InitDataTilesY; iy++)
				m_tmp_data[hb::shared::view::MapDataBufferX + ix][hb::shared::view::MapDataBufferY + 1 + iy] = m_data[hb::shared::view::MapDataBufferX + ix][hb::shared::view::MapDataBufferY + iy];
		m_pivot_y--;
		break;
	case direction::northeast:
		for (ix = 0; ix < hb::shared::view::InitDataTilesX; ix++)
			for (iy = 0; iy < hb::shared::view::InitDataTilesY; iy++)
				m_tmp_data[hb::shared::view::MapDataBufferX + ix][hb::shared::view::MapDataBufferY + 1 + iy] = m_data[hb::shared::view::MapDataBufferY + ix][hb::shared::view::MapDataBufferY + iy];
		m_pivot_x++;
		m_pivot_y--;
		break;
	case direction::east:
		for (ix = 0; ix < hb::shared::view::InitDataTilesX; ix++)
			for (iy = 0; iy < hb::shared::view::InitDataTilesY + 1; iy++)
				m_tmp_data[hb::shared::view::MapDataBufferX + ix][hb::shared::view::MapDataBufferY + iy] = m_data[hb::shared::view::MapDataBufferY + ix][hb::shared::view::MapDataBufferY + iy];
		m_pivot_x++;
		break;
	case direction::southeast:
		for (ix = 0; ix < hb::shared::view::InitDataTilesX; ix++)
			for (iy = 0; iy < hb::shared::view::InitDataTilesY; iy++)
				m_tmp_data[hb::shared::view::MapDataBufferX + ix][hb::shared::view::MapDataBufferY + iy] = m_data[hb::shared::view::MapDataBufferY + ix][hb::shared::view::MapDataBufferY + 1 + iy];
		m_pivot_x++;
		m_pivot_y++;
		break;
	case direction::south:
		for (ix = 0; ix < hb::shared::view::InitDataTilesX + 1; ix++)
			for (iy = 0; iy < hb::shared::view::InitDataTilesY; iy++)
				m_tmp_data[hb::shared::view::MapDataBufferX + ix][hb::shared::view::MapDataBufferY + iy] = m_data[hb::shared::view::MapDataBufferX + ix][hb::shared::view::MapDataBufferY + 1 + iy];
		m_pivot_y++;
		break;
	case direction::southwest:
		for (ix = 0; ix < hb::shared::view::InitDataTilesX; ix++)
			for (iy = 0; iy < hb::shared::view::InitDataTilesY; iy++)
				m_tmp_data[hb::shared::view::MapDataBufferY + ix][hb::shared::view::MapDataBufferY + iy] = m_data[hb::shared::view::MapDataBufferX + ix][hb::shared::view::MapDataBufferY + 1 + iy];
		m_pivot_x--;
		m_pivot_y++;
		break;
	case direction::west:
		for (ix = 0; ix < hb::shared::view::InitDataTilesX; ix++)
			for (iy = 0; iy < hb::shared::view::InitDataTilesY + 1; iy++)
				m_tmp_data[hb::shared::view::MapDataBufferY + ix][hb::shared::view::MapDataBufferY + iy] = m_data[hb::shared::view::MapDataBufferX + ix][hb::shared::view::MapDataBufferY + iy];
		m_pivot_x--;
		break;
	case direction::northwest:
		for (ix = 0; ix < hb::shared::view::InitDataTilesX; ix++)
			for (iy = 0; iy < hb::shared::view::InitDataTilesY; iy++)
				m_tmp_data[hb::shared::view::MapDataBufferY + ix][hb::shared::view::MapDataBufferY + 1 + iy] = m_data[hb::shared::view::MapDataBufferX + ix][hb::shared::view::MapDataBufferY + iy];
		m_pivot_x--;
		m_pivot_y--;
		break;
	default:
		break;
	}
	for (ix = 0; ix < MapDataSizeX; ix++)
		for (iy = 0; iy < MapDataSizeY; iy++)
			m_data[ix][iy] = m_tmp_data[ix][iy];
}

bool CMapData::get_is_locatable(short sX, short sY)
{
	int dX, dY;
	if ((sX < m_pivot_x) || (sX > m_pivot_x + MapDataSizeX) ||
		(sY < m_pivot_y) || (sY > m_pivot_y + MapDataSizeY)) return false;
	dX = sX - m_pivot_x;
	dY = sY - m_pivot_y;
	//Helltrayn 28/05/09. A�adimos esto para corregir el bug MIM que cierra el cliente
	if (dX <= 0 || dY <= 0) return false;
	// Allow pathing through dying entities — server already considers them dead
	if (m_data[dX][dY].m_owner_type != 0 && m_data[dX][dY].m_animation.m_action != Type::Dying) return false;
	if (m_tile[sX][sY].m_bIsMoveAllowed == false) return false;
	if (m_data[dX][dY].m_dynamic_object_type == dynamic_object::Mineral1) return false; // 4
	if (m_data[dX][dY].m_dynamic_object_type == dynamic_object::Mineral2) return false; // 5

	if (m_data[dX + 1][dY + 1].m_owner_type == hb::shared::owner::Wyvern) return false;
	if (m_data[dX + 1][dY].m_owner_type == hb::shared::owner::Wyvern) return false;
	if ((dY > 0) && (m_data[dX + 1][dY - 1].m_owner_type == hb::shared::owner::Wyvern)) return false;
	if (m_data[dX][dY + 1].m_owner_type == hb::shared::owner::Wyvern) return false;
	if (m_data[dX][dY].m_owner_type == hb::shared::owner::Wyvern) return false;
	if ((dY > 0) && (m_data[dX][dY - 1].m_owner_type == hb::shared::owner::Wyvern)) return false;
	if ((dX > 0) && (m_data[dX - 1][dY + 1].m_owner_type == hb::shared::owner::Wyvern)) return false;
	if ((dX > 0) && (m_data[dX - 1][dY].m_owner_type == hb::shared::owner::Wyvern)) return false;
	if ((dX > 0) && (dY > 0) && (m_data[dX - 1][dY - 1].m_owner_type == hb::shared::owner::Wyvern)) return false;
	if (m_data[dX + 1][dY + 1].m_owner_type == hb::shared::owner::FireWyvern) return false;
	if (m_data[dX + 1][dY].m_owner_type == hb::shared::owner::FireWyvern) return false;
	if ((dY > 0) && (m_data[dX + 1][dY - 1].m_owner_type == hb::shared::owner::FireWyvern)) return false;
	if (m_data[dX][dY + 1].m_owner_type == hb::shared::owner::FireWyvern) return false;
	if (m_data[dX][dY].m_owner_type == hb::shared::owner::FireWyvern) return false;
	if ((dY > 0) && (m_data[dX][dY - 1].m_owner_type == hb::shared::owner::FireWyvern)) return false;
	if ((dX > 0) && (m_data[dX - 1][dY + 1].m_owner_type == hb::shared::owner::FireWyvern)) return false;
	if ((dX > 0) && (m_data[dX - 1][dY].m_owner_type == hb::shared::owner::FireWyvern)) return false;
	if ((dX > 0) && (dY > 0) && (m_data[dX - 1][dY - 1].m_owner_type == hb::shared::owner::FireWyvern)) return false;
	if (m_data[dX + 1][dY + 1].m_owner_type == hb::shared::owner::Abaddon) return false;
	if (m_data[dX + 1][dY].m_owner_type == hb::shared::owner::Abaddon) return false;
	if ((dY > 0) && (m_data[dX + 1][dY - 1].m_owner_type == hb::shared::owner::Abaddon)) return false;
	if (m_data[dX][dY + 1].m_owner_type == hb::shared::owner::Abaddon) return false;
	if (m_data[dX][dY].m_owner_type == hb::shared::owner::Abaddon) return false;
	if ((dY > 0) && (m_data[dX][dY - 1].m_owner_type == hb::shared::owner::Abaddon)) return false;
	if ((dX > 0) && (m_data[dX - 1][dY + 1].m_owner_type == hb::shared::owner::Abaddon)) return false;
	if ((dX > 0) && (m_data[dX - 1][dY].m_owner_type == hb::shared::owner::Abaddon)) return false;
	if ((dX > 0) && (dY > 0) && (m_data[dX - 1][dY - 1].m_owner_type == hb::shared::owner::Abaddon)) return false;
	if (m_data[dX + 1][dY + 1].m_owner_type == hb::shared::owner::Gate) return false;
	if (m_data[dX + 1][dY].m_owner_type == hb::shared::owner::Gate) return false;
	if ((dY > 0) && (m_data[dX + 1][dY - 1].m_owner_type == hb::shared::owner::Gate)) return false;
	if (m_data[dX][dY + 1].m_owner_type == hb::shared::owner::Gate) return false;
	if (m_data[dX][dY].m_owner_type == hb::shared::owner::Gate) return false;
	if ((dY > 0) && (m_data[dX][dY - 1].m_owner_type == hb::shared::owner::Gate)) return false;
	if ((dX > 0) && (m_data[dX - 1][dY + 1].m_owner_type == hb::shared::owner::Gate)) return false;
	if ((dX > 0) && (m_data[dX - 1][dY].m_owner_type == hb::shared::owner::Gate)) return false;
	if ((dX > 0) && (dY > 0) && (m_data[dX - 1][dY - 1].m_owner_type == hb::shared::owner::Gate)) return false;
	return true;
}

bool CMapData::is_teleport_loc(short sX, short sY)
{
	if ((sX < m_pivot_x) || (sX > m_pivot_x + MapDataSizeX) ||
		(sY < m_pivot_y) || (sY > m_pivot_y + MapDataSizeY)) return false;

	if (m_tile[sX][sY].m_bIsTeleport == false) return false;

	return true;
}

namespace
{
	// HH-0247: set_owner sets `reason` before each early `return false`; Debug journals the drop when the call ends
	struct owner_outcome
	{
		uint16_t object_id;
		int x;
		int y;
		const char* reason = nullptr;
#ifdef DEF_CLAUDE_TESTING
		~owner_outcome()
		{
			if (reason == nullptr) return;
			hb::client::journal_record(hb::client::journal_channel::net_packet, "owner_place_dropped", [&](hb::client::journal_fields& fields)
			{
				fields.add("object_id", object_id).add("x", x).add("y", y).add("reason", reason);
			});
		}
#endif
	};
}

bool CMapData::set_owner(uint16_t object_id, int sX, int sY, int type, direction dir, const hb::shared::entity::PlayerAppearance& appearance, const hb::shared::entity::PlayerStatus& status, std::string& name, short action, short v1, short v2, short v3, int pre_loc, int frame, short npcConfigId)
{
	int   iX, iY, dX, dY;
	int   chat_index, add;
	std::string tmp_name;
	uint32_t time;
	int   effect_type, effect_frame, effect_total_frame;
	bool  use_abs_pos = false;
	uint16_t original_object_id = object_id;
#ifdef DEF_CLAUDE_TESTING
	// HH-0247: an entity whose recorded tile lies outside the map window is dropped; the record names the tile and the window origin
	const auto note_window_drop = [&](int tile_x, int tile_y)
	{
		hb::client::journal_record(hb::client::journal_channel::net_packet, "owner_out_of_window", [&](hb::client::journal_fields& fields)
		{
			fields.add("object_id", object_id).add("x", tile_x).add("y", tile_y).add("pivot_x", m_pivot_x).add("pivot_y", m_pivot_y);
		});
	};
#endif
	owner_outcome outcome{ original_object_id, sX, sY };
	const uint16_t local_player_id = static_cast<uint16_t>(m_game->m_player->m_player_object_id);
	// The tile the server puts another entity on, checked before its old tile is cleared (HH-0248). The server is
	// authoritative, so a live occupant is evicted; a dying one is left for the corpse move below. The local player is
	// never evicted: the entity keeps its old tile, and the next update that names a tile places it. The local
	// player's own placement is not checked here, nor a corpse (pre_loc 1), which takes the dead layer and shares its
	// tile with a live owner.
	const auto clear_destination = [&](int x, int y)
	{
		const CTile& dest = m_data[x][y];
		if ((pre_loc != 0) || (object_id == local_player_id) || (dest.m_owner_type == 0) || (dest.m_object_id == object_id)
			|| (dest.m_animation.m_action == Type::Dying))
			return true;
		if (dest.m_object_id == local_player_id)
		{
			outcome.reason = "dest_occupied_by_player";
			return false;
		}
		evict_owner(x, y, object_id);
		return true;
	};
	hb::shared::entity::PlayerStatus localStatus = status;
	hb::shared::entity::PlayerAppearance localAppearance = appearance;
	short localNpcConfigId = npcConfigId;
	// Track old motion offset for seamless tile transitions during continuous movement
	carried_slide old_slide;

	if ((m_pivot_x == -1) || (m_pivot_y == -1))
	{
		outcome.reason = "no_pivot";
		return false;
	}
	tmp_name.clear();
	tmp_name = name;
	time = m_frame_time;
	effect_type = effect_frame = effect_total_frame = 0;
	// Offset-id updates that name the entity's tile (EntityUpdates pos) place it there rather than step it by dir
	if ((hb::shared::object_id::IsNearbyOffset(object_id)) &&
		((action == Type::stop) || (action == Type::Move) || (action == Type::Run) ||
			(action == Type::DamageMove) || (action == Type::Damage) ||
			(action == Type::AttackMove) || (action == Type::Dying))) {
		if ((sX >= m_pivot_x) && (sX < m_pivot_x + MapDataSizeX) &&
			(sY >= m_pivot_y) && (sY < m_pivot_y + MapDataSizeY)) {
			use_abs_pos = true;
		}
	}
	if ((!hb::shared::object_id::IsNearbyOffset(object_id))
		&& ((sX < m_pivot_x) || (sX >= m_pivot_x + MapDataSizeX)
			|| (sY < m_pivot_y) || (sY >= m_pivot_y + MapDataSizeY)))
	{
		drop_pending(object_id, "leave");
		if (m_object_id_cache_loc_x[object_id] > 0)
		{
			iX = m_object_id_cache_loc_x[object_id] - m_pivot_x;
			iY = m_object_id_cache_loc_y[object_id] - m_pivot_y;
			if ((iX < 0) || (iX >= MapDataSizeX) || (iY < 0) || (iY >= MapDataSizeY))
			{
#ifdef DEF_CLAUDE_TESTING
				note_window_drop(iX + m_pivot_x, iY + m_pivot_y);
#endif
				m_object_id_cache_loc_x[object_id] = 0;
				m_object_id_cache_loc_y[object_id] = 0;
				outcome.reason = "left_view_out_of_window";
				return false;
			}

			if (m_data[iX][iY].m_object_id == object_id)
			{
				// Left the view: the tile keeps no id either, or a later bodiless update or state for it would find
				// this tile and bring the entity back without its name (HH-0240)
				m_data[iX][iY].m_object_id = 0;
				m_data[iX][iY].m_owner_type = 0;
				m_data[iX][iY].m_npc_config_id = -1;
				m_data[iX][iY].m_owner_name.clear();
				m_data[iX][iY].m_motion.reset(); // left the view: the tile keeps no slide
				name.clear();

				m_game->get_floating_text().clear(m_data[iX][iY].m_chat_msg);
				m_data[iX][iY].m_chat_msg = 0;
				m_data[iX][iY].m_effect_type = 0;
				m_object_id_cache_loc_x[object_id] = 0;
				m_object_id_cache_loc_y[object_id] = 0;
				outcome.reason = "left_view_removed";
				return false;
			}
		}
		else if (m_object_id_cache_loc_x[object_id] < 0)
		{
			iX = abs(m_object_id_cache_loc_x[object_id]) - m_pivot_x;
			iY = abs(m_object_id_cache_loc_y[object_id]) - m_pivot_y;
			if ((iX < 0) || (iX >= MapDataSizeX) || (iY < 0) || (iY >= MapDataSizeY))
			{
#ifdef DEF_CLAUDE_TESTING
				note_window_drop(iX + m_pivot_x, iY + m_pivot_y);
#endif
				m_object_id_cache_loc_x[object_id] = 0;
				m_object_id_cache_loc_y[object_id] = 0;
				outcome.reason = "left_view_out_of_window";
				return false;
			}
			if ((m_data[iX][iY].m_dead_owner_frame == -1) && (m_data[iX][iY].m_dead_object_id == object_id))
			{
				m_data[iX][iY].m_dead_owner_frame = 0;
				m_data[iX][iY].m_dead_owner_time = m_frame_time; // Reset timer for smooth fade
				name.clear();
				m_game->get_floating_text().clear(m_data[iX][iY].m_dead_chat_msg);
				m_data[iX][iY].m_dead_chat_msg = 0;
				m_object_id_cache_loc_x[object_id] = 0;
				m_object_id_cache_loc_y[object_id] = 0;
				outcome.reason = "left_view_dead_fade";
				return false;
			}
		}

		for (iX = 0; iX < MapDataSizeX; iX++)
			for (iY = 0; iY < MapDataSizeY; iY++)
			{
				if (m_data[iX][iY].m_object_id == object_id)
				{
					m_data[iX][iY].m_object_id = 0; // left the view: no id kept (HH-0240)
					m_data[iX][iY].m_owner_type = 0;
					m_data[iX][iY].m_npc_config_id = -1;
					m_data[iX][iY].m_owner_name.clear();
					m_data[iX][iY].m_motion.reset(); // left the view: the tile keeps no slide
					name.clear();
					m_game->get_floating_text().clear(m_data[iX][iY].m_chat_msg);
					m_data[iX][iY].m_chat_msg = 0;
					m_object_id_cache_loc_x[object_id] = 0;
					m_object_id_cache_loc_y[object_id] = 0;
					m_data[iX][iY].m_effect_type = 0;
					outcome.reason = "left_view_removed";
					return false;
				}

				if ((m_data[iX][iY].m_dead_owner_frame == -1) && (m_data[iX][iY].m_dead_object_id == object_id))
				{
					m_data[iX][iY].m_dead_owner_frame = 0;
					m_data[iX][iY].m_dead_owner_time = m_frame_time; // Reset timer for smooth fade
					name.clear();
					m_game->get_floating_text().clear(m_data[iX][iY].m_dead_chat_msg);
					m_data[iX][iY].m_dead_chat_msg = 0;
					m_object_id_cache_loc_x[object_id] = 0;
					m_object_id_cache_loc_y[object_id] = 0;
					outcome.reason = "left_view_dead_fade";
					return false;
				}
			}
		name.clear();
		m_object_id_cache_loc_x[object_id] = 0; // nothing found: the id's cache must not outlive the leave (HH-0250)
		m_object_id_cache_loc_y[object_id] = 0;
		outcome.reason = "left_view_not_found";
		return false;
	}
	chat_index = 0;

	bool found_old = false;

	if ((!hb::shared::object_id::IsNearbyOffset(object_id)) && (action != Type::NullAction))
	{
		tmp_name.clear();
		tmp_name = name;
		dX = sX - m_pivot_x;
		dY = sY - m_pivot_y;
		if (!clear_destination(dX, dY))
		{
			// A body entry must place (the server has set the bit): it waits for the local player to leave the tile
			hold_pending(object_id, { sX, sY, dir, static_cast<short>(type), npcConfigId, appearance, status, name, true }, "player_tile");
			return false;
		}
		if (m_object_id_cache_loc_x[object_id] > 0)
		{
			iX = m_object_id_cache_loc_x[object_id] - m_pivot_x;
			iY = m_object_id_cache_loc_y[object_id] - m_pivot_y;
			if ((iX < 0) || (iX >= MapDataSizeX) || (iY < 0) || (iY >= MapDataSizeY))
			{
#ifdef DEF_CLAUDE_TESTING
				note_window_drop(iX + m_pivot_x, iY + m_pivot_y);
#endif
				// A body entry is an appear and must place: a stale cache is dropped, not obeyed (HH-0250).
				m_object_id_cache_loc_x[object_id] = 0;
				m_object_id_cache_loc_y[object_id] = 0;
			}
			else if (m_data[iX][iY].m_object_id == object_id)
			{
				chat_index = m_data[iX][iY].m_chat_msg;
				effect_type = m_data[iX][iY].m_effect_type;
				effect_frame = m_data[iX][iY].m_effect_frame;
				effect_total_frame = m_data[iX][iY].m_effect_total_frame;

				// Capture old motion offset and direction for seamless continuous movement
				old_slide = carry_of(m_data[iX][iY].m_motion, time);
				// The slide is carried in old_slide: a vacated tile keeps none, so its next occupant
				// does not inherit it through queue_move (HH-0141). Landing back on the same tile keeps it.
				if (iX != dX || iY != dY)
					m_data[iX][iY].m_motion.reset();

				m_data[iX][iY].m_object_id = 0; //-1; v1.41
				m_data[iX][iY].m_chat_msg = 0; // v1.4
				m_data[iX][iY].m_owner_type = 0;
				m_data[iX][iY].m_npc_config_id = -1;
				m_data[iX][iY].m_owner_name.clear();
				m_object_id_cache_loc_x[object_id] = sX;
				m_object_id_cache_loc_y[object_id] = sY;
				found_old = true;
			}
		}
		if (!found_old && m_object_id_cache_loc_x[object_id] < 0)
		{
			iX = abs(m_object_id_cache_loc_x[object_id]) - m_pivot_x;
			iY = abs(m_object_id_cache_loc_y[object_id]) - m_pivot_y;
			if ((iX < 0) || (iX >= MapDataSizeX) || (iY < 0) || (iY >= MapDataSizeY))
			{
#ifdef DEF_CLAUDE_TESTING
				note_window_drop(iX + m_pivot_x, iY + m_pivot_y);
#endif
				m_object_id_cache_loc_x[object_id] = 0;
				m_object_id_cache_loc_y[object_id] = 0;
			}
			else if ((m_data[iX][iY].m_dead_owner_frame == -1) && (m_data[iX][iY].m_dead_object_id == object_id))
			{
				chat_index = m_data[iX][iY].m_dead_chat_msg;
				effect_type = m_data[iX][iY].m_effect_type;
				effect_frame = m_data[iX][iY].m_effect_frame;
				effect_total_frame = m_data[iX][iY].m_effect_total_frame;
				m_data[iX][iY].m_dead_object_id = 0;
				m_data[iX][iY].m_dead_chat_msg = 0; // v1.4
				m_data[iX][iY].m_dead_owner_type = 0;
				m_object_id_cache_loc_x[object_id] = -1 * sX;
				m_object_id_cache_loc_y[object_id] = -1 * sY;
				found_old = true;
			}
		}

		if (!found_old)
		{
			add = 7;
			for (iX = sX - add; iX <= sX + add && !found_old; iX++)
				for (iY = sY - add; iY <= sY + add; iY++)
				{
					if (iX < m_pivot_x) break;
					else if (iX >= m_pivot_x + MapDataSizeX) break;
					if (iY < m_pivot_y) break;
					else if (iY >= m_pivot_y + MapDataSizeY) break;
					if (m_data[iX - m_pivot_x][iY - m_pivot_y].m_object_id == object_id)
					{
						chat_index = m_data[iX - m_pivot_x][iY - m_pivot_y].m_chat_msg;
						effect_type = m_data[iX - m_pivot_x][iY - m_pivot_y].m_effect_type;
						effect_frame = m_data[iX - m_pivot_x][iY - m_pivot_y].m_effect_frame;
						effect_total_frame = m_data[iX - m_pivot_x][iY - m_pivot_y].m_effect_total_frame;
						m_data[iX - m_pivot_x][iY - m_pivot_y].m_object_id = 0; //-1; v1.41
						m_data[iX - m_pivot_x][iY - m_pivot_y].m_chat_msg = 0;
						m_data[iX - m_pivot_x][iY - m_pivot_y].m_owner_type = 0;
						m_data[iX - m_pivot_x][iY - m_pivot_y].m_npc_config_id = -1;
						m_data[iX - m_pivot_x][iY - m_pivot_y].m_effect_type = 0;
						m_data[iX - m_pivot_x][iY - m_pivot_y].m_owner_name.clear();
						old_slide = carry_of(m_data[iX - m_pivot_x][iY - m_pivot_y].m_motion, time);
						if (iX - m_pivot_x != dX || iY - m_pivot_y != dY)
							m_data[iX - m_pivot_x][iY - m_pivot_y].m_motion.reset(); // vacated: no slide to inherit
						m_object_id_cache_loc_x[object_id] = sX;
						m_object_id_cache_loc_y[object_id] = sY;
						found_old = true;
						break;
					}

					if (m_data[iX - m_pivot_x][iY - m_pivot_y].m_dead_object_id == object_id)
					{
						chat_index = m_data[iX - m_pivot_x][iY - m_pivot_y].m_dead_chat_msg;
						effect_type = m_data[iX - m_pivot_x][iY - m_pivot_y].m_effect_type;
						effect_frame = m_data[iX - m_pivot_x][iY - m_pivot_y].m_effect_frame;
						effect_total_frame = m_data[iX - m_pivot_x][iY - m_pivot_y].m_effect_total_frame;
						m_data[iX - m_pivot_x][iY - m_pivot_y].m_dead_object_id = 0; //-1; v1.41
						m_data[iX - m_pivot_x][iY - m_pivot_y].m_dead_chat_msg = 0;
						m_data[iX - m_pivot_x][iY - m_pivot_y].m_dead_owner_type = 0;
						m_data[iX - m_pivot_x][iY - m_pivot_y].m_dead_owner_name.clear();
						m_object_id_cache_loc_x[object_id] = -1 * sX;
						m_object_id_cache_loc_y[object_id] = -1 * sY;
						found_old = true;
						break;
					}
				}
		}
		if (!found_old)
		{
			m_object_id_cache_loc_x[object_id] = sX;
			m_object_id_cache_loc_y[object_id] = sY;
		}
	}
	else
	{
		if (action != Type::NullAction)// ObjectID
			object_id = hb::shared::object_id::ToRealID(object_id);
		// v1.5 Crash
		if (hb::shared::object_id::IsNearbyOffset(object_id))
		{
			outcome.reason = "nearby_id_unresolved";
			return false;
		}
		if (m_object_id_cache_loc_x[object_id] > 0)
		{
			iX = m_object_id_cache_loc_x[object_id] - m_pivot_x;
			iY = m_object_id_cache_loc_y[object_id] - m_pivot_y;
			if ((iX < 0) || (iX >= MapDataSizeX) || (iY < 0) || (iY >= MapDataSizeY))
			{
#ifdef DEF_CLAUDE_TESTING
				note_window_drop(iX + m_pivot_x, iY + m_pivot_y);
#endif
				m_object_id_cache_loc_x[object_id] = 0;
				m_object_id_cache_loc_y[object_id] = 0;
				outcome.reason = "old_cache_out_of_window";
				return false;
			}
			if (m_data[iX][iY].m_object_id == object_id)
			{
				dX = iX;
				dY = iY;
				if (use_abs_pos) {
					dX = sX - m_pivot_x;
					dY = sY - m_pivot_y;
				}
				else {
					switch (action) {
					case Type::Run:
					case Type::Move:
					case Type::DamageMove:
					case Type::AttackMove:
						hb::shared::direction::ApplyOffset(dir, dX, dY);
						break;
					default:
						break;
					}
				}
				if (!clear_destination(dX, dY))
				{
					name.clear();
					return false;
				}
				chat_index = m_data[iX][iY].m_chat_msg;
				if (action != Type::NullAction)
				{
					type = m_data[iX][iY].m_owner_type;
					localNpcConfigId = m_data[iX][iY].m_npc_config_id;
					localAppearance = m_data[iX][iY].m_appearance;
					localStatus = m_data[iX][iY].m_status;
					effect_type = m_data[iX][iY].m_effect_type;
					effect_frame = m_data[iX][iY].m_effect_frame;
					effect_total_frame = m_data[iX][iY].m_effect_total_frame;
				}
				tmp_name.clear();
				tmp_name = m_data[iX][iY].m_owner_name;
				name.clear();
				name = m_data[iX][iY].m_owner_name;
				m_data[iX][iY].m_object_id = 0; //-1; v1.41
				m_data[iX][iY].m_chat_msg = 0;
				m_data[iX][iY].m_owner_type = 0;
				m_data[iX][iY].m_npc_config_id = -1;
				m_data[iX][iY].m_effect_type = 0;
				m_data[iX][iY].m_owner_name.clear();
				// Nearby-offset steps carry the slide too, or each restarts from the full tile (HH-0141)
				old_slide = carry_of(m_data[iX][iY].m_motion, time);
				if (iX != dX || iY != dY)
					m_data[iX][iY].m_motion.reset(); // vacated: no slide to inherit
				m_object_id_cache_loc_x[object_id] = dX + m_pivot_x;
				m_object_id_cache_loc_y[object_id] = dY + m_pivot_y;
				found_old = true;
			}
		}
		if (!found_old && m_object_id_cache_loc_x[object_id] < 0)
		{
			iX = abs(m_object_id_cache_loc_x[object_id]) - m_pivot_x;
			iY = abs(m_object_id_cache_loc_y[object_id]) - m_pivot_y;
			if ((iX < 0) || (iX >= MapDataSizeX) || (iY < 0) || (iY >= MapDataSizeY))
			{
#ifdef DEF_CLAUDE_TESTING
				note_window_drop(iX + m_pivot_x, iY + m_pivot_y);
#endif
				m_object_id_cache_loc_x[object_id] = 0;
				m_object_id_cache_loc_y[object_id] = 0;
				outcome.reason = "old_cache_out_of_window";
				return false;
			}
			if ((m_data[iX][iY].m_dead_owner_frame == -1) && (m_data[iX][iY].m_dead_object_id == object_id))
			{
				dX = iX;
				dY = iY;
				if (use_abs_pos) {
					dX = sX - m_pivot_x;
					dY = sY - m_pivot_y;
				}
				else {
					switch (action) {
					case Type::Move:
					case Type::Run:
					case Type::DamageMove:
					case Type::AttackMove:
						hb::shared::direction::ApplyOffset(dir, dX, dY);
						break;
					default:
						break;
					}
				}
				if (!clear_destination(dX, dY))
				{
					name.clear();
					return false;
				}
				chat_index = m_data[iX][iY].m_dead_chat_msg;
				if (action != Type::NullAction) {
					type = m_data[iX][iY].m_dead_owner_type;
					localAppearance = m_data[iX][iY].m_dead_appearance;
					localStatus = m_data[iX][iY].m_deadStatus;
				}
				tmp_name.clear();
				tmp_name = m_data[iX][iY].m_dead_owner_name;
				name.clear();
				name = m_data[iX][iY].m_dead_owner_name;
				m_data[iX][iY].m_dead_object_id = 0; // -1; v1.41
				m_data[iX][iY].m_dead_chat_msg = 0;
				m_data[iX][iY].m_dead_owner_type = 0;
				m_data[iX][iY].m_dead_owner_name.clear();
				m_object_id_cache_loc_x[object_id] = -1 * (dX + m_pivot_x);
				m_object_id_cache_loc_y[object_id] = -1 * (dY + m_pivot_y);
				found_old = true;
			}
		}

		if (!found_old)
		{
			for (iX = 0; iX < MapDataSizeX && !found_old; iX++)
				for (iY = 0; iY < MapDataSizeY; iY++)
				{
					if (m_data[iX][iY].m_object_id == object_id)
					{
						dX = iX;
						dY = iY;
						if (use_abs_pos) {
							dX = sX - m_pivot_x;
							dY = sY - m_pivot_y;
						}
						else {
							switch (action) {
							case Type::Run:
							case Type::Move:
							case Type::DamageMove:
							case Type::AttackMove:
								hb::shared::direction::ApplyOffset(dir, dX, dY);
								break;
							default:
								break;
							}
						}
						if (!clear_destination(dX, dY))
						{
							name.clear();
							return false;
						}
						chat_index = m_data[iX][iY].m_chat_msg;
						if (action != Type::NullAction) {
							type = m_data[iX][iY].m_owner_type;
							localNpcConfigId = m_data[iX][iY].m_npc_config_id;
							localAppearance = m_data[iX][iY].m_appearance;
							localStatus = m_data[iX][iY].m_status;
							effect_type = m_data[iX][iY].m_effect_type;
							effect_frame = m_data[iX][iY].m_effect_frame;
							effect_total_frame = m_data[iX][iY].m_effect_total_frame;
						}
						tmp_name.clear();
						tmp_name = m_data[iX][iY].m_owner_name;
						name.clear();
						name = m_data[iX][iY].m_owner_name;
						m_data[iX][iY].m_object_id = 0; //-1; v1.41
						m_data[iX][iY].m_chat_msg = 0;
						m_data[iX][iY].m_owner_type = 0;
						m_data[iX][iY].m_npc_config_id = -1;
						m_data[iX][iY].m_effect_type = 0;
						m_data[iX][iY].m_owner_name.clear();
						old_slide = carry_of(m_data[iX][iY].m_motion, time);
						if (iX != dX || iY != dY)
							m_data[iX][iY].m_motion.reset(); // vacated: no slide to inherit
						m_object_id_cache_loc_x[object_id] = dX + m_pivot_x;
						m_object_id_cache_loc_y[object_id] = dY + m_pivot_y;
						found_old = true;
						break;
					}
					if (m_data[iX][iY].m_dead_object_id == object_id)
					{
						dX = iX;
						dY = iY;
						if (use_abs_pos) {
							dX = sX - m_pivot_x;
							dY = sY - m_pivot_y;
						}
						else {
							switch (action) {
							case Type::Move:
							case Type::Run:
							case Type::DamageMove:
							case Type::AttackMove:
								hb::shared::direction::ApplyOffset(dir, dX, dY);
								break;
							default:
								break;
							}
						}
						if (!clear_destination(dX, dY))
						{
							name.clear();
							return false;
						}
						chat_index = m_data[iX][iY].m_dead_chat_msg;
						if (action != Type::NullAction) {
							type = m_data[iX][iY].m_dead_owner_type;
							localNpcConfigId = m_data[iX][iY].m_dead_npc_config_id;
							localAppearance = m_data[iX][iY].m_dead_appearance;
							localStatus = m_data[iX][iY].m_deadStatus;
						}
						tmp_name.clear();
						tmp_name = m_data[iX][iY].m_dead_owner_name;
						name.clear();
						name = m_data[iX][iY].m_dead_owner_name;
						m_data[iX][iY].m_dead_object_id = 0; //-1; v1.41
						m_data[iX][iY].m_dead_chat_msg = 0;
						m_data[iX][iY].m_dead_owner_type = 0;
						m_data[iX][iY].m_dead_npc_config_id = -1;
						m_data[iX][iY].m_effect_type = 0;
						m_data[iX][iY].m_dead_owner_name.clear();
						m_object_id_cache_loc_x[object_id] = -1 * (dX + m_pivot_x);
						m_object_id_cache_loc_y[object_id] = -1 * (dY + m_pivot_y);
						found_old = true;
						break;
					}
				}
		}
		const bool carries_body = !hb::shared::object_id::IsNearbyOffset(original_object_id);
		const auto pending = found_old ? m_pending_owners.end() : m_pending_owners.find(object_id);
		if (pending != m_pending_owners.end())
		{
			// A pending entity (HH-0252): an update that names its tile (a body entry always does) places it there,
			// from its own body or the stored one, through the placement below. One that names none places it on the
			// tile the server last named, when that is free now (HH-0255); otherwise the entry stays pending and only
			// the update is dropped.
			[[maybe_unused]] const char* place_reason = (use_abs_pos || carries_body) ? "tile_update" : "no_tile_update";
			if (!use_abs_pos && !carries_body)
			{
				// A step names where it started: the entity lands one tile on, as on the cache paths
				int target_x = pending->second.x;
				int target_y = pending->second.y;
				switch (action)
				{
				case Type::Move:
				case Type::Run:
				case Type::DamageMove:
				case Type::AttackMove:
					hb::shared::direction::ApplyOffset(dir, target_x, target_y);
					break;
				default:
					break;
				}
				if (!tile_is_free(target_x, target_y))
				{
					name.clear();
					outcome.reason = "pending_no_tile";
					return false;
				}
				sX = target_x;
				sY = target_y;
			}
			// A reference, not the iterator: an eviction below can store the occupant and rehash the map
			const pending_owner& held = pending->second;
			dX = sX - m_pivot_x;
			dY = sY - m_pivot_y;
			if (!clear_destination(dX, dY))
			{
				name.clear();
				return false; // still the local player's tile: it stays pending
			}
			if (!carries_body)
			{
				type = held.type;
				localNpcConfigId = held.npc_config_id;
				localAppearance = held.appearance;
				localStatus = held.status;
				tmp_name = held.name;
			}
			name = tmp_name;
#ifdef DEF_CLAUDE_TESTING
			hb::client::journal_record(hb::client::journal_channel::net_packet, "owner_pending_placed", [&](hb::client::journal_fields& fields)
			{
				fields.add("object_id", object_id).add("action", action).add("x", sX).add("y", sY).add("has_body", carries_body)
					.add("reason", place_reason);
			});
#endif
			m_pending_owners.erase(object_id);
			m_object_id_cache_loc_x[object_id] = (pre_loc == 0) ? sX : -sX;
			m_object_id_cache_loc_y[object_id] = (pre_loc == 0) ? sY : -sY;
			found_old = true;
		}
		if (!found_old)
		{
#ifdef DEF_CLAUDE_TESTING
			// An update for an id this client does not hold. The server sends the body before any update, so each one
			// is a broken invariant (HH-0248): it is dropped, and nothing is asked for. Any count above 0 is investigated.
			hb::client::journal_record(hb::client::journal_channel::net_packet, "entity_update_unheld", [&](hb::client::journal_fields& fields)
			{
				fields.add("object_id", object_id).add("action", action).add("x", sX).add("y", sY)
					.add("has_body", carries_body);
			});
#endif
			name.clear();
			outcome.reason = "old_not_found";
			return false;
		}
	}

	if (pre_loc == 0 && m_data[dX][dY].m_owner_type != 0)
	{
		if (action == Type::Dying)
		{
			dX = sX - m_pivot_x;
			dY = sY - m_pivot_y;
		}
		if (m_data[dX][dY].m_animation.m_action == Type::Dying)
		{
			m_data[dX][dY].m_dead_object_id = m_data[dX][dY].m_object_id;
			m_data[dX][dY].m_dead_owner_type = m_data[dX][dY].m_owner_type;
			m_data[dX][dY].m_dead_npc_config_id = m_data[dX][dY].m_npc_config_id;
			m_data[dX][dY].m_dead_dir = m_data[dX][dY].m_animation.m_dir;
			m_data[dX][dY].m_dead_appearance = m_data[dX][dY].m_appearance;
			m_data[dX][dY].m_deadStatus = m_data[dX][dY].m_status;
			m_data[dX][dY].m_dead_owner_frame = -1;
			m_data[dX][dY].m_dead_owner_time = time;
			m_data[dX][dY].m_dead_owner_name = m_data[dX][dY].m_owner_name;
			m_data[dX][dY].m_dead_chat_msg = m_data[dX][dY].m_chat_msg;
			m_data[dX][dY].m_object_id = 0;
			m_data[dX][dY].m_owner_type = 0;
			m_data[dX][dY].m_npc_config_id = -1;
			m_data[dX][dY].m_chat_msg = 0;
			m_data[dX][dY].m_owner_name.clear();
			m_object_id_cache_loc_x[m_data[dX][dY].m_dead_object_id] = -1 * m_object_id_cache_loc_x[m_data[dX][dY].m_dead_object_id];
			m_object_id_cache_loc_y[m_data[dX][dY].m_dead_object_id] = -1 * m_object_id_cache_loc_y[m_data[dX][dY].m_dead_object_id];

			if (m_data[dX][dY].m_effect_type != 0)
			{
				m_data[dX][dY].m_effect_type = 0;
				m_data[dX][dY].m_effect_frame = 0;
				m_data[dX][dY].m_effect_total_frame = 0;
				m_data[dX][dY].m_effect_time = 0;
			}
		}
	}

	// A corpse (pre_loc 1) takes the dead layer and shares its tile with a live owner. A live entity whose tile is still
	// held (the corpse move above did not free it) evicts the occupant, as clear_destination does; only the local
	// player's own placement, or a tile the local player holds, is refused.
	if ((pre_loc == 0) && (m_data[dX][dY].m_owner_type != 0))
	{
		if ((object_id != local_player_id) && (m_data[dX][dY].m_object_id != local_player_id))
		{
			evict_owner(dX, dY, object_id);
		}
		else
		{
#ifdef DEF_CLAUDE_TESTING
			// HH-0247: found_old true means the old tile was already cleared on this path
			hb::client::journal_record(hb::client::journal_channel::net_packet, "owner_place_refused", [&](hb::client::journal_fields& fields)
			{
				fields.add("object_id", object_id).add("x", dX + m_pivot_x).add("y", dY + m_pivot_y)
					.add("occupant_id", m_data[dX][dY].m_object_id).add("occupant_type", m_data[dX][dY].m_owner_type)
					.add("old_tile_cleared", found_old).add("pre_loc", pre_loc);
			});
#endif
			if (object_id == local_player_id)
			{
				outcome.reason = "dest_occupied";
				return false;
			}
			// Its old tile is already cleared: it waits for the local player to leave this one
			hold_pending(object_id, { dX + m_pivot_x, dY + m_pivot_y, dir, static_cast<short>(type), localNpcConfigId, localAppearance, localStatus, tmp_name, true }, "player_tile");
			outcome.reason = "dest_occupied_by_player";
			return false;
		}
	}

	// Held again by any other path (a body entry, a stale tile found): a pending copy is stale
	if (!m_pending_owners.empty()) drop_pending(object_id, "held");

	if (pre_loc == 0)
	{
		m_data[dX][dY].m_object_id = object_id;
		m_data[dX][dY].m_owner_type = type;
		m_data[dX][dY].m_npc_config_id = localNpcConfigId;
		m_data[dX][dY].m_appearance = localAppearance;
		m_data[dX][dY].m_status = localStatus;
		m_data[dX][dY].m_v1 = v1;
		m_data[dX][dY].m_v2 = v2;
		m_data[dX][dY].m_v3 = v3;
		m_data[dX][dY].m_effect_type = effect_type;
		m_data[dX][dY].m_effect_frame = effect_frame;
		m_data[dX][dY].m_effect_total_frame = effect_total_frame;
		m_data[dX][dY].m_owner_name.clear();
		m_data[dX][dY].m_owner_name = tmp_name;
		// Placement is done; the animator decides what plays (HH-0140). A server action restarts the animation;
		// NullAction, Confirm and Reject start stop only on a tile that never had a clip.
		const bool server_action = (action != Type::NullAction) && (action != MsgType::Confirm) && (action != MsgType::Reject);
		m_data[dX][dY].m_animation.play(static_cast<short>(type), action, dir, static_cast<int8_t>(frame),
			server_action ? hb::client::animation::interrupt::always : hb::client::animation::interrupt::if_idle);
		if (server_action)
		{
			// The local player's step chains where the action controller will start it (later of now and the last
			// step's motion end, read only), so a hitch cannot set the slide and the cadence apart (HH-0141)
			const uint32_t motion_end = m_game->m_player->m_Controller.action().motion_end();
			if (object_id == static_cast<uint16_t>(m_game->m_player->m_player_object_id) && old_slide.moving && motion_end != 0)
			{
				old_slide.ends_at = later(time, motion_end);
			}
			start_tile_slide(m_data[dX][dY].m_motion, static_cast<short>(type), action, dir, time, localStatus, old_slide);
		}
		m_data[dX][dY].m_chat_msg = chat_index;
		if (localAppearance.effect_type != 0)
		{
			m_data[dX][dY].m_effect_type = localAppearance.effect_type;
			if (action == Type::NullAction)
			{
				m_data[dX][dY].m_effect_frame = 0;
				m_data[dX][dY].m_effect_time = time;
			}
			switch (m_data[dX][dY].m_effect_type) {
			case 1: m_data[dX][dY].m_effect_total_frame = 13; break;
			case 2: m_data[dX][dY].m_effect_total_frame = 11; break;
			}
		}
		else
		{
			m_data[dX][dY].m_effect_type = 0;
		}
	}
	else // pre_loc == 1
	{
		m_data[dX][dY].m_dead_object_id = object_id;
		m_data[dX][dY].m_dead_owner_type = type;
		m_data[dX][dY].m_dead_npc_config_id = localNpcConfigId;
		m_data[dX][dY].m_dead_dir = dir;
		m_data[dX][dY].m_dead_appearance = localAppearance;
		m_data[dX][dY].m_deadStatus = localStatus;
		m_data[dX][dY].m_dead_owner_name.clear();
		m_data[dX][dY].m_dead_owner_name = tmp_name;
		m_data[dX][dY].m_dead_owner_time = time;
		m_data[dX][dY].m_dead_chat_msg = chat_index;
		if (localAppearance.effect_type != 0)
		{
			m_data[dX][dY].m_effect_type = localAppearance.effect_type;
			if (action == Type::NullAction)
			{
				m_data[dX][dY].m_effect_frame = 0;
				m_data[dX][dY].m_effect_time = time;
			}
			switch (m_data[dX][dY].m_effect_type) {
			case 1: m_data[dX][dY].m_effect_total_frame = 13; break;
			case 2: m_data[dX][dY].m_effect_total_frame = 11; break;
			}
		}
		else
		{
			m_data[dX][dY].m_effect_type = 0;
		}
	}
	// The local player's placement is how it leaves a tile: a pending entity waiting on that tile can be placed now
	if ((object_id == local_player_id) && (pre_loc == 0) && !m_pending_owners.empty()) place_pending_on_free_tiles();
	return true;
}






int CMapData::object_frame_counter(const std::string& player_name, short view_point_x, short view_point_y)
{
	int dX, dY, val;
	uint32_t time, real_time, frame_time;
	int  ret;
	int  dir;
	static uint32_t S_dwUpdateTime = GameClock::get_time_ms();
	int   center_x, center_y, dist;
	bool  auto_update = false, dynObjsNeedUpdate = false;
	long  lPan;

	ret = 0;
	time = real_time = GameClock::get_time_ms();
	if ((time - m_frame_time) >= 1)
		m_frame_time = time;

	val = view_point_x - (m_pivot_x * 32);
	center_x = (val / 32) + VIEW_CENTER_TILE_X();
	val = view_point_y - (m_pivot_y * 32);
	center_y = (val / 32) + VIEW_CENTER_TILE_Y();
	m_rect_x = m_game->m_vdl_x - m_pivot_x;
	m_rect_y = m_game->m_vdl_y - m_pivot_y;

	dynObjsNeedUpdate = (time - m_dynamic_object_frame_time) > 100;
	auto_update = (time - S_dwUpdateTime) > 40;

	// PERFORMANCE OPTIMIZATION: Only process tiles near player's view
	// Screen is ~LOGICAL_WIDTHxLOGICAL_HEIGHT pixels = ~20x15 tiles, add buffer for effects
	// OLD: Processed all 60x55 = 3300 tiles every frame
	// NEW: Process only ~35x30 = 1050 tiles (68% reduction)
	int halfViewX = VIEW_TILE_WIDTH() / 2;
	int halfViewY = VIEW_TILE_HEIGHT() / 2;
	int bufferX = 5;
	int bufferY = 6;
	int startX = center_x - (halfViewX + bufferX);
	int endX = center_x + (halfViewX + bufferX + 1);
	int startY = center_y - (halfViewY + bufferY);
	int endY = center_y + (halfViewY + bufferY);
	if (startX < 0) startX = 0;
	if (startY < 0) startY = 0;
	if (endX > MapDataSizeX) endX = MapDataSizeX;
	if (endY > MapDataSizeY) endY = MapDataSizeY;

	for (dX = startX; dX < endX; dX++)
		for (dY = startY; dY < endY; dY++)
		{
			dist = (abs(center_x - dX) + abs(center_y - dY)) / 2;
			lPan = halfViewX > 0 ? ((dX - center_x) * 100) / halfViewX : 0;

			// Dynamic Object
			if (dynObjsNeedUpdate)//00496B99  JBE 00496F43
			{
				m_data[dX][dY].m_effect_frame++;
				switch (m_data[dX][dY].m_effect_type) {
				case 1:
					if (m_data[dX][dY].m_effect_total_frame < m_data[dX][dY].m_effect_frame)
						m_data[dX][dY].m_effect_frame = 4;
					break;
				case 2:
					if (m_data[dX][dY].m_effect_total_frame < m_data[dX][dY].m_effect_frame)
						m_data[dX][dY].m_effect_frame = 3;
					break;
				}
				if ((m_data[dX][dY].m_dynamic_object_type != 0))
				{
					m_data[dX][dY].m_dynamic_object_frame++;
					switch (m_data[dX][dY].m_dynamic_object_type) {
					case dynamic_object::Spike:
						if (m_data[dX][dY].m_dynamic_object_frame >= 13)
							m_data[dX][dY].m_dynamic_object_frame = 0;
						break;

					case dynamic_object::IceStorm:
						if (m_data[dX][dY].m_dynamic_object_frame >= 10)
							m_data[dX][dY].m_dynamic_object_frame = 0;
						break;

					case dynamic_object::Fire:// Firewall
					case dynamic_object::Fire3: // by Snoopy(FireBow)
						if (m_data[dX][dY].m_dynamic_object_frame >= 24)
							m_data[dX][dY].m_dynamic_object_frame = 0;
						if (m_data[dX][dY].m_dynamic_object_frame == 1)
						{
							audio_manager::get().play_game_sound(sound_type::effect, 9, dist);
						}
						break;

					case dynamic_object::Fire2:	//  // Crusade buildings burning.
						if (m_data[dX][dY].m_dynamic_object_frame > 27)
							m_data[dX][dY].m_dynamic_object_frame = 0;
						if (m_data[dX][dY].m_dynamic_object_frame == 1)
						{
							audio_manager::get().play_game_sound(sound_type::effect, 9, dist);
						}
						if ((m_data[dX][dY].m_dynamic_object_frame % 6) == 0)
						{
							m_game->m_effect_manager->add_effect(EffectType::MS_CRUSADE_CASTING, (m_pivot_x + dX) * 32 + (rand() % 10 - 5) + 5, (m_pivot_y + dY) * 32, 0, 0, 0, 0);
							m_game->m_effect_manager->add_effect(EffectType::MS_FIRE_SMOKE, (m_pivot_x + dX) * 32, (m_pivot_y + dY) * 32, 0, 0, 0, 0);
						}
						break;

					case dynamic_object::FishObject:
						if ((rand() % 12) == 1)
							m_game->m_effect_manager->add_effect(EffectType::BUBBLES_DRUNK, (m_pivot_x + dX) * 32 + m_data[dX][dY].m_dynamic_object_data_1, (m_pivot_y + dY) * 32 + m_data[dX][dY].m_dynamic_object_data_2, 0, 0, 0);
						break;

					case dynamic_object::Fish:
						if ((time - m_data[dX][dY].m_dynamic_object_time) < 100) break;
						m_data[dX][dY].m_dynamic_object_time = time;
						if (m_data[dX][dY].m_dynamic_object_frame >= 15) m_data[dX][dY].m_dynamic_object_frame = 0;
						if ((rand() % 15) == 1) m_game->m_effect_manager->add_effect(EffectType::BUBBLES_DRUNK, (m_pivot_x + dX) * 32 + m_data[dX][dY].m_dynamic_object_data_1, (m_pivot_y + dY) * 32 + m_data[dX][dY].m_dynamic_object_data_2, 0, 0, 0);
						dir = CMisc::get_next_move_dir(m_data[dX][dY].m_dynamic_object_data_1, m_data[dX][dY].m_dynamic_object_data_2, 0, 0);
						switch (dir) {
						case 1:
							m_data[dX][dY].m_dynamic_object_data_4 -= 2;
							break;
						case 2:
							m_data[dX][dY].m_dynamic_object_data_4 -= 2;
							m_data[dX][dY].m_dynamic_object_data_3 += 2;
							break;
						case 3:
							m_data[dX][dY].m_dynamic_object_data_3 += 2;
							break;
						case 4:
							m_data[dX][dY].m_dynamic_object_data_3 += 2;
							m_data[dX][dY].m_dynamic_object_data_4 += 2;
							break;
						case 5:
							m_data[dX][dY].m_dynamic_object_data_4 += 2;
							break;
						case 6:
							m_data[dX][dY].m_dynamic_object_data_3 -= 2;
							m_data[dX][dY].m_dynamic_object_data_4 += 2;
							break;
						case 7:
							m_data[dX][dY].m_dynamic_object_data_3 -= 2;
							break;
						case 8:
							m_data[dX][dY].m_dynamic_object_data_3 -= 2;
							m_data[dX][dY].m_dynamic_object_data_4 -= 2;
							break;
						}

						if (m_data[dX][dY].m_dynamic_object_data_3 < -12) m_data[dX][dY].m_dynamic_object_data_3 = -12;
						if (m_data[dX][dY].m_dynamic_object_data_3 > 12) m_data[dX][dY].m_dynamic_object_data_3 = 12;
						if (m_data[dX][dY].m_dynamic_object_data_4 < -12) m_data[dX][dY].m_dynamic_object_data_4 = -12;
						if (m_data[dX][dY].m_dynamic_object_data_4 > 12) m_data[dX][dY].m_dynamic_object_data_4 = 12;

						m_data[dX][dY].m_dynamic_object_data_1 += m_data[dX][dY].m_dynamic_object_data_3;
						m_data[dX][dY].m_dynamic_object_data_2 += m_data[dX][dY].m_dynamic_object_data_4;
						break;

					case dynamic_object::PCloudBegin:
						if (m_data[dX][dY].m_dynamic_object_frame >= 8)
						{
							m_data[dX][dY].m_dynamic_object_type = dynamic_object::PCloudLoop;
							m_data[dX][dY].m_dynamic_object_frame = rand() % 8;
						}
						break;

					case dynamic_object::PCloudLoop:
						if (m_data[dX][dY].m_dynamic_object_frame >= 8)
						{
							m_data[dX][dY].m_dynamic_object_frame = 0;
						}
						break;

					case dynamic_object::PCloudEnd:
						if (m_data[dX][dY].m_dynamic_object_frame >= 8)
						{
							m_data[dX][dY].m_dynamic_object_type = 0;
						}
						break;

					case dynamic_object::AresdenFlag1:
						if (m_data[dX][dY].m_dynamic_object_frame >= 4)
						{
							m_data[dX][dY].m_dynamic_object_frame = 0;
						}
						break;

					case dynamic_object::ElvineFlag1:
						if (m_data[dX][dY].m_dynamic_object_frame >= 8)
						{
							m_data[dX][dY].m_dynamic_object_frame = 4;
						}
						break;
					}
				}
			}

			// Dead think 00496F43
			if (m_data[dX][dY].m_dead_owner_type != 0)
			{
				// Player corpses persist until revive/restart — only NPC corpses auto-fade
				bool is_player_corpse = hb::shared::owner::is_player(m_data[dX][dY].m_dead_owner_type);
				if (!is_player_corpse && (m_data[dX][dY].m_dead_owner_frame == -1) && ((time - m_data[dX][dY].m_dead_owner_time) > corpse_linger_time_ms))
				{
					// Auto-start fade after linger delay (NPCs only)
					m_data[dX][dY].m_dead_owner_frame = 0;
					m_data[dX][dY].m_dead_owner_time = time;
					if (ret == 0)
					{
						ret = -1;
						S_dwUpdateTime = time;
					}
				}
				else if ((m_data[dX][dY].m_dead_owner_frame >= 0) && ((time - m_data[dX][dY].m_dead_owner_time) > 150))
				{
					m_data[dX][dY].m_dead_owner_time = time;
					m_data[dX][dY].m_dead_owner_frame++;
					if (ret == 0)
					{
						ret = -1;
						S_dwUpdateTime = time;
					}
					if (m_data[dX][dY].m_dead_owner_frame > 10)
					{
						m_data[dX][dY].m_dead_object_id = 0;
						m_data[dX][dY].m_dead_owner_type = 0;
						m_data[dX][dY].m_dead_owner_name.clear();
					}
				}
			}

			// Alive thing 00496FD8
			if (m_data[dX][dY].m_owner_type != 0)
			{
				// The animator advances by elapsed ms at the clip's frame time through the shared status rule (HH-0140).
				const hb::client::animation::play_modifiers modifiers{ m_data[dX][dY].m_status.attack_delay,
					m_data[dX][dY].m_status.frozen, m_game->m_player->m_skill_mastery[4] == 100 };
#ifdef DEF_CLAUDE_TESTING
				// The tuning view's held entity plays its clip on the view's clock, with no frame events and no finish
				// handling (HH-0140 G4 S5)
				if (hb::client::animation::tuning::get().drive(m_data[dX][dY], real_time, modifiers))
				{
					continue;
				}
#endif
				const bool frame_changed = m_data[dX][dY].m_animation.update(time, modifiers);
				frame_time = static_cast<uint32_t>(m_data[dX][dY].m_animation.frame_ms());

				if (frame_changed)
				{
					// The clip's frame events, for every frame crossed, while the tile still holds the clip and its
					// owner (before the finish handling below turns it into stop, a corpse or an empty tile).
					fire_frame_events(dX, dY, dist, lPan);
					if (ret == 0)
					{
						ret = -1;
						S_dwUpdateTime = time;
					}
					if (m_data[dX][dY].m_owner_name == player_name)
					{
						ret = 1;
						S_dwUpdateTime = time;
						if ((real_time - m_frame_check_time) > frame_time)
							m_frame_adjust_time = ((real_time - m_frame_check_time) - frame_time);
						m_frame_check_time = real_time;
					}
					if (m_data[dX][dY].m_animation.is_finished())
					{
						if ((m_rect_x <= dX) && ((m_rect_x + 25) >= dX)
							&& (m_rect_y <= dY) && ((m_rect_y + 19) >= dY))
							// (!) Ower -> DeadOwner 004971AB
						{
							if (m_data[dX][dY].m_animation.m_action == Type::Dying) //10
							{
								m_data[dX][dY].m_dead_object_id = m_data[dX][dY].m_object_id;
								m_data[dX][dY].m_dead_owner_type = m_data[dX][dY].m_owner_type;
								m_data[dX][dY].m_dead_npc_config_id = m_data[dX][dY].m_npc_config_id;
								m_data[dX][dY].m_dead_dir = m_data[dX][dY].m_animation.m_dir;
								m_data[dX][dY].m_dead_appearance = m_data[dX][dY].m_appearance;
								m_data[dX][dY].m_deadStatus = m_data[dX][dY].m_status;
								m_data[dX][dY].m_dead_chat_msg = m_data[dX][dY].m_chat_msg; // v1.411
								m_data[dX][dY].m_dead_owner_frame = -1;
								m_data[dX][dY].m_dead_owner_time = time;
								m_data[dX][dY].m_dead_owner_name = m_data[dX][dY].m_owner_name;
								m_data[dX][dY].m_object_id = 0;
								m_data[dX][dY].m_owner_type = 0;
								m_data[dX][dY].m_npc_config_id = -1;
								m_data[dX][dY].m_owner_name.clear();
								m_object_id_cache_loc_x[m_data[dX][dY].m_dead_object_id] = -1 * m_object_id_cache_loc_x[m_data[dX][dY].m_dead_object_id];
								m_object_id_cache_loc_y[m_data[dX][dY].m_dead_object_id] = -1 * m_object_id_cache_loc_y[m_data[dX][dY].m_dead_object_id];
							}
							else
							{
								m_data[dX][dY].m_animation.play_idle();
							}
							if (m_data[dX][dY].m_owner_name == player_name)
							{
								ret = 2;
								S_dwUpdateTime = time;
							}
						}
						else
						{
							m_data[dX][dY].m_object_id = 0;
							m_data[dX][dY].m_owner_type = 0;
							m_data[dX][dY].m_npc_config_id = -1;
							m_data[dX][dY].m_owner_name.clear();
							m_game->get_floating_text().clear(m_data[dX][dY].m_chat_msg);
						}
					}
					// Not frame-keyed, so not a frame event: an ESG, GMG or ManaStone at stop twinkles at random on any frame
					// change (after the finish handling, so also on the stop play_idle() starts).
					if (m_data[dX][dY].m_animation.m_action == Type::stop)
					{
						switch (m_data[dX][dY].m_owner_type) {
						case hb::shared::owner::EnergyShield: // ESG
						case hb::shared::owner::GrandMagicGenerator: // GMG
						case hb::shared::owner::ManaStone: // ManaStone
							if ((rand() % 40) == 25)
							{
								m_game->m_effect_manager->add_effect(EffectType::STAR_TWINKLE, (m_pivot_x + dX) * 32 + (rand() % 60 - 30), (m_pivot_y + dY) * 32 - (rand() % 100) - 5, 0, 0, -(rand() % 12), 0);
								m_game->m_effect_manager->add_effect(EffectType::STAR_TWINKLE, (m_pivot_x + dX) * 32 + (rand() % 60 - 30), (m_pivot_y + dY) * 32 - (rand() % 100) - 5, 0, 0, -(rand() % 12), 0);
								m_game->m_effect_manager->add_effect(EffectType::STAR_TWINKLE, (m_pivot_x + dX) * 32 + (rand() % 60 - 30), (m_pivot_y + dY) * 32 - (rand() % 100) - 5, 0, 0, -(rand() % 12), 0);
								m_game->m_effect_manager->add_effect(EffectType::STAR_TWINKLE, (m_pivot_x + dX) * 32 + (rand() % 60 - 30), (m_pivot_y + dY) * 32 - (rand() % 100) - 5, 0, 0, -(rand() % 12), 0);
							}
							break;
						}
					}
				}
			}
		}
#ifdef DEF_CLAUDE_TESTING
	hb::client::animation::tuning::get().end_pass();
#endif
	if (auto_update)
	{
		S_dwUpdateTime = time;
		if (ret == 0)
			return -1;
	}
	if (dynObjsNeedUpdate) m_dynamic_object_frame_time = time; //v1.4
	return ret;
}

namespace
{
	// Past this much time in one update (a tile back in the processed window, a long hitch) only the frame the clip
	// landed on fires its events, as the old per-frame switches did, rather than a burst of the whole clip.
	constexpr uint32_t frame_event_catch_up_ms = 500;

	// The pixel offset of a sliding tile on a frame of its 8-frame step (the old switches' frame_move_dots * steps
	// left, back from the tile it moves to), so trail effects stay with the sprite.
	void slide_offset(direction dir, int frame, short& dx, short& dy)
	{
		dx = dy = 0;
		if (dir < 1 || dir > 8)
		{
			return;
		}
		const int d = (32 / 8) * (8 - frame);
		dx = static_cast<short>(-OffsetX[dir] * d);
		dy = static_cast<short>(-OffsetY[dir] * d);
	}

	// The hit sound of a damage value class in v2: 5 hand, 6 blade, 7 arrow.
	int hit_sound_index(short v2)
	{
		if ((v2 >= 1) && (v2 <= 39))
		{
			return 6;
		}
		if ((v2 >= 40) && (v2 <= 59))
		{
			return 7;
		}
		return 5;
	}
}

void CMapData::fire_frame_events(int dX, int dY, int dist, long pan)
{
	const hb::client::animation::animator& animation = m_data[dX][dY].m_animation;
	const hb::client::animation::library& clips = hb::client::animation::library::get();
	const short owner_type = m_data[dX][dY].m_owner_type;
	// A player action with no clip plays stop, but fires nothing, as before.
	if (clips.resolve(owner_type, animation.m_action) != animation.m_action)
	{
		return;
	}
	const bool every_crossed = animation.last_elapsed_ms() <= frame_event_catch_up_ms;
	for (const hb::client::animation::frame_event& event : clips.find(owner_type, animation.m_action).events)
	{
		if (every_crossed ? animation.crossed(event.frame) : event.frame == animation.m_current_frame)
		{
			fire_frame_event(dX, dY, event, dist, pan);
		}
	}
}

// What each frame event does: the bodies of the old per-frame switches of object_frame_counter, one per kind. A body
// that read the current frame reads the event's frame.
void CMapData::fire_frame_event(int dX, int dY, const hb::client::animation::frame_event& event, int dist, long pan)
{
	namespace kind = hb::client::animation::frame_event_kind;
	namespace wc = hb::shared::item::weapon_class;
	CTile& tile = m_data[dX][dY];
	const int tile_x = m_pivot_x + dX;
	const int tile_y = m_pivot_y + dY;
	const int px = tile_x * 32;
	const int py = tile_y * 32;
	const bool shows_glare = (((tile.m_appearance.weapon_glare | tile.m_appearance.shield_glare) != 0)
		|| tile.m_status.gm_mode) && !tile.m_status.invisibility;
	const auto weapon = [&]()
	{
		const int16_t id = tile.m_appearance.weapon_item_id;
		CItem* config = (id > 0) ? m_game->get_item_config(id) : nullptr;
		return config ? config->get_weapon_class() : wc::none;
	};
	// The swing sound of a weapon class; 0 for none.
	const auto swing_sound = [](wc::weapon_class weapon_class)
	{
		switch (weapon_class)
		{
		case wc::dagger: case wc::short_sword: return 1;
		case wc::long_sword: case wc::fencing: return 2;
		case wc::axe: case wc::hammer: case wc::wand: return 18;
		case wc::bow: return 3;
		default: return 0;
		}
	};
	short dx = 0;
	short dy = 0;

	switch (event.kind)
	{
	case kind::sound_character:
		audio_manager::get().play_game_sound(sound_type::character, event.value, dist, pan);
		break;
	case kind::sound_character_unpanned:
		audio_manager::get().play_game_sound(sound_type::character, event.value, dist);
		break;
	case kind::sound_monster:
		audio_manager::get().play_game_sound(sound_type::monster, event.value, dist, pan);
		break;
	case kind::sound_effect:
		audio_manager::get().play_game_sound(sound_type::effect, event.value, dist, pan);
		break;
	case kind::glare_stars:
		if (shows_glare)
		{
			for (int i = 0; i < event.value; i++)
			{
				m_game->m_effect_manager->add_effect(EffectType::STAR_TWINKLE, px + (rand() % 20 - 10), py - (rand() % 50) - 5, 0, 0, -(rand() % 8), 0);
			}
		}
		break;
	case kind::angel_stars:
		if ((tile.m_status.angel_percent > rand() % 6) && tile.m_status.HasAngelType() && !tile.m_status.invisibility)
		{
			m_game->m_effect_manager->add_effect(EffectType::STAR_TWINKLE, px + (rand() % 15 + 10), py - (rand() % 30) - 50, 0, 0, -(rand() % 8), 0);
		}
		break;
	case kind::glare_trail:
		if (shows_glare)
		{
			slide_offset(tile.m_animation.m_dir, event.frame, dx, dy);
			for (int i = 0; i < event.value; i++)
			{
				m_game->m_effect_manager->add_effect(EffectType::STAR_TWINKLE, px + dx + (rand() % 20 - 10), py + dy - (rand() % 50) - 5, 0, 0, -(rand() % 8), 0);
			}
		}
		break;
	case kind::footprint_trail:
		slide_offset(tile.m_animation.m_dir, event.frame, dx, dy);
		m_game->m_effect_manager->add_effect(weather_manager::get().is_raining() ? EffectType::FOOTPRINT_RAIN : EffectType::FOOTPRINT,
			px + dx, py + dy, 0, 0, 0, 0);
		break;
	case kind::dash_dust:
	{
		const EffectType print = weather_manager::get().is_raining() ? EffectType::FOOTPRINT_RAIN : EffectType::FOOTPRINT;
		for (int i = 0; i < 5; i++)
		{
			m_game->m_effect_manager->add_effect(print, px + ((rand() % 20) - 10), py + ((rand() % 20) - 10), 0, 0, 0, 0);
		}
		break;
	}
	case kind::swing_blade: // dagger, short sword, long sword, fencing
	case kind::swing_heavy: // axe, hammer, wand
	case kind::swing_bow:
		// In war mode, whenever the clip's event frame is crossed; the event's kind picks the weapon group.
		if (tile.m_appearance.is_walking)
		{
			const int sound = swing_sound(weapon());
			const bool in_group = (event.kind == kind::swing_heavy) ? sound == 18
				: (event.kind == kind::swing_bow) ? sound == 3
				: (sound == 1 || sound == 2);
			if (in_group)
			{
				audio_manager::get().play_game_sound(sound_type::character, sound, dist, pan);
			}
		}
		break;
	case kind::dash_swing:
	{
		const int sound = swing_sound(weapon());
		if (sound != 0)
		{
			audio_manager::get().play_game_sound(sound_type::character, sound, dist, pan);
		}
		break;
	}
	case kind::critical_hit:
		if (tile.m_v3 >= 20)
		{
			if (m_game->has_hero_set(tile.m_appearance, tile.m_owner_type) == 1) // warrior hero set
			{
				m_game->m_effect_manager->add_effect(EffectType::WAR_HERO_SET, tile_x, tile_y, tile_x, tile_y, 0, 1);
			}
			audio_manager::get().play_game_sound(sound_type::character, event.value, dist, pan);
		}
		break;
	case kind::attack_release:
		if (tile.m_appearance.is_walking) // war mode
		{
			if (tile.m_v3 != 1) // not melee
			{
				m_game->m_effect_manager->add_effect(static_cast<EffectType>(tile.m_v3), tile_x, tile_y, tile_x + tile.m_v1, tile_y + tile.m_v2, 0, tile.m_owner_type);
				if (tile.m_v3 >= 20)
				{
					audio_manager::get().play_game_sound(sound_type::effect, 43, dist, pan);
				}
			}
			const EffectType blade = (tile.m_appearance.weapon_item_id == 845) ? EffectType::STORM_BLADE : EffectType::GATE_ROUND; // 845 StormBringer
			m_game->m_effect_manager->add_effect(blade, tile_x, tile_y, tile_x + tile.m_v1, tile_y + tile.m_v2, 0, tile.m_owner_type);
		}
		break;
	case kind::mage_hero_set:
		if (m_game->has_hero_set(tile.m_appearance, tile.m_owner_type) == 2)
		{
			m_game->m_effect_manager->add_effect(EffectType::MAGE_HERO_SET, tile_x, tile_y, tile_x, tile_y, 0, 1);
		}
		break;
	case kind::mass_mm_aura:
		if (tile.m_v1 == 82)
		{
			m_game->m_effect_manager->add_effect(EffectType::MASS_MM_AURA_CASTER, px, py, 0, 0, 0, 0);
		}
		break;
	case kind::hit:
		audio_manager::get().play_game_sound(sound_type::character, hit_sound_index(tile.m_v2), dist, pan);
		m_game->m_effect_manager->add_effect(EffectType::NORMAL_HIT, tile_x, tile_y, 0, 0, 0, event.value);
		break;
	case kind::hit_npc:
	{
		const int sound = hit_sound_index(tile.m_v2);
		audio_manager::get().play_game_sound(sound_type::character, sound, dist, pan);
		if (sound == 7) // an arrow: the mark where it hit rather than a spark
		{
			m_game->m_effect_manager->add_effect(EffectType::FOOTPRINT, px, py, 0, 0, 0, tile.m_owner_type);
		}
		else
		{
			m_game->m_effect_manager->add_effect(EffectType::NORMAL_HIT, tile_x, tile_y, 0, 0, 0, 4);
		}
		break;
	}
	case kind::ice_golem_mist:
	{
		const EffectType mist = (event.value == 1) ? EffectType::ICE_GOLEM_EFFECT_1
			: (event.value == 2) ? EffectType::ICE_GOLEM_EFFECT_2 : EffectType::ICE_GOLEM_EFFECT_3;
		m_game->m_effect_manager->add_effect(mist, px + (rand() % 40 - 20), py + (rand() % 40 - 20), 0, 0, 0);
		m_game->m_effect_manager->add_effect(mist, px + (rand() % 40 - 20), py + (rand() % 40 - 20), 0, 0, 0);
		break;
	}
	case kind::ice_golem_aura:
		if (event.value == 1)
		{
			m_game->m_effect_manager->add_effect(EffectType::AURA_EFFECT_1, px, py, 0, 0, 0, 0);
		}
		else
		{
			m_game->m_effect_manager->add_effect(EffectType::AURA_EFFECT_2, px, py, 0, 0, 0);
		}
		break;
	case kind::turret_bolt:
		m_game->m_effect_manager->add_effect(EffectType::GATE_ROUND, m_pivot_x + tile.m_v1, m_pivot_y + tile.m_v2, m_pivot_x + tile.m_v1 + dX, m_pivot_y + tile.m_v2 + dY, 0, 87);
		break;
	case kind::turret_arrow:
		m_game->m_effect_manager->add_effect(EffectType::ARROW_FLYING, m_pivot_x + tile.m_v1, m_pivot_y + tile.m_v2, m_pivot_x + tile.m_v1 + dX, m_pivot_y + tile.m_v2 + dY, 0, 89);
		break;
	case kind::npc_arrow:
		if (tile.m_v3 == 2)
		{
			m_game->m_effect_manager->add_effect(EffectType::ARROW_FLYING, tile_x, tile_y, tile_x + tile.m_v1, tile_y + tile.m_v2, 0, tile.m_owner_type * 1000);
		}
		break;
	case kind::crusade_explosion:
	{
		const int y = py + event.value;
		m_game->m_effect_manager->add_effect(EffectType::MS_CRUSADE_EXPLOSION, px, y, 0, 0, 0, 0);
		for (int i = 0; i < 5; i++)
		{
			m_game->m_effect_manager->add_effect(EffectType::BURST_LARGE, px + 5 - (rand() % 10), y + 5 - (rand() % 10), 0, 0, -1 * (rand() % 2));
		}
		for (int i = 0; i < 3; i++)
		{
			m_game->m_effect_manager->add_effect(EffectType::MS_CRUSADE_CASTING, px + 30 - (rand() % 60), y + 30 - (rand() % 60), 0, 0, -1 * (rand() % 2));
		}
		break;
	}
	default:
		break;
	}
}


bool CMapData::set_item(short sX, short sY, short item_id, const hb::shared::item::item_instance_data& data, bool drop_effect)
{
	int dX, dY;
	int abs_x, abs_y, dist;
	if ((sX < m_pivot_x) || (sX >= m_pivot_x + MapDataSizeX) ||
		(sY < m_pivot_y) || (sY >= m_pivot_y + MapDataSizeY))
	{
		return false;
	}

	dX = sX - m_pivot_x;
	dY = sY - m_pivot_y;

	m_data[dX][dY].m_item_id = item_id;
	m_data[dX][dY].m_item = data;

	abs_x = abs(((m_game->m_Camera.get_x() / 32) + VIEW_CENTER_TILE_X()) - sX);
	abs_y = abs(((m_game->m_Camera.get_y() / 32) + VIEW_CENTER_TILE_Y()) - sY);

	if (abs_x > abs_y) dist = abs_x;
	else dist = abs_y;

	if (item_id != 0)
	{
		if (drop_effect == true)
		{
			audio_manager::get().play_game_sound(sound_type::effect, 11, dist);
			m_game->m_effect_manager->add_effect(EffectType::FOOTPRINT, (m_pivot_x + dX) * 32, (m_pivot_y + dY) * 32, 0, 0, 0, 0);
			m_game->m_effect_manager->add_effect(EffectType::FOOTPRINT, (m_pivot_x + dX) * 32 + (10 - (rand() % 20)), (m_pivot_y + dY) * 32 + (10 - (rand() % 20)), 0, 0, (rand() % 2), 0);
			m_game->m_effect_manager->add_effect(EffectType::FOOTPRINT, (m_pivot_x + dX) * 32 + (10 - (rand() % 20)), (m_pivot_y + dY) * 32 + (10 - (rand() % 20)), 0, 0, (rand() % 2), 0);
		}
	}

	return true;
}

bool CMapData::set_dead_owner(uint16_t object_id, short sX, short sY, short type, direction dir, const hb::shared::entity::PlayerAppearance& appearance, const hb::shared::entity::PlayerStatus& status, std::string& name, short npcConfigId)
{
	int  dX, dY;
	std::string tmp_name;
	bool erase_flag = false;

	tmp_name = name;
	if ((sX < m_pivot_x) || (sX >= m_pivot_x + MapDataSizeX) ||
		(sY < m_pivot_y) || (sY >= m_pivot_y + MapDataSizeY))
	{
		for (dX = 0; dX < MapDataSizeX; dX++)
			for (dY = 0; dY < MapDataSizeY; dY++)
			{
				if (m_data[dX][dY].m_dead_owner_name == tmp_name)
				{
					m_data[dX][dY].m_dead_owner_type = 0;
					m_data[dX][dY].m_dead_npc_config_id = -1;
					m_data[dX][dY].m_dead_owner_name.clear();
				}
			}
		return false;
	}

	for (dX = sX - 2; dX <= sX + 2; dX++)
		for (dY = sY - 2; dY <= sY + 2; dY++)
		{
			if (dX < m_pivot_x) break;
			else
				if (dX > m_pivot_x + MapDataSizeX) break;
			if (dY < m_pivot_y) break;
			else
				if (dY > m_pivot_y + MapDataSizeY) break;

			if (m_data[dX - m_pivot_x][dY - m_pivot_y].m_dead_owner_name == tmp_name)
			{
				m_data[dX - m_pivot_x][dY - m_pivot_y].m_dead_owner_type = 0;
				m_data[dX - m_pivot_x][dY - m_pivot_y].m_dead_npc_config_id = -1;
				m_data[dX - m_pivot_x][dY - m_pivot_y].m_dead_owner_name.clear();
				erase_flag = true;
			}
		}

	if (erase_flag != true) {
		for (dX = 0; dX < MapDataSizeX; dX++)
			for (dY = 0; dY < MapDataSizeY; dY++) {

				if (m_data[dX][dY].m_dead_owner_name == tmp_name) {
					m_data[dX][dY].m_dead_owner_type = 0;
					m_data[dX][dY].m_dead_npc_config_id = -1;
					m_data[dX][dY].m_dead_owner_name.clear();
				}

			}
	}

	dX = sX - m_pivot_x;
	dY = sY - m_pivot_y;

	m_data[dX][dY].m_dead_object_id = object_id;
	m_data[dX][dY].m_dead_owner_type = type;
	m_data[dX][dY].m_dead_npc_config_id = npcConfigId;
	m_data[dX][dY].m_dead_dir = dir;
	m_data[dX][dY].m_dead_appearance = appearance;
	m_data[dX][dY].m_deadStatus = status;
	m_data[dX][dY].m_dead_owner_frame = -1;
	m_data[dX][dY].m_dead_owner_time = m_frame_time;
	m_data[dX][dY].m_dead_owner_name = tmp_name;

	m_object_id_cache_loc_x[object_id] = -1 * sX;
	m_object_id_cache_loc_y[object_id] = -1 * sY;



	return true;
}

bool CMapData::set_chat_msg_owner(uint16_t object_id, short sX, short sY, int index)
{
	int dX, dY;

	if ((sX != -10) || (sY != -10))
	{
		if ((sX < m_pivot_x) || (sX >= m_pivot_x + MapDataSizeX) ||
			(sY < m_pivot_y) || (sY >= m_pivot_y + MapDataSizeY))
		{
			return false;
		}
		for (dX = sX - 4; dX <= sX + 4; dX++)
			for (dY = sY - 4; dY <= sY + 4; dY++)
			{
				if (dX < m_pivot_x) break;
				else
					if (dX > m_pivot_x + MapDataSizeX) break;
				if (dY < m_pivot_y) break;
				else
					if (dY > m_pivot_y + MapDataSizeY) break;

				if (m_data[dX - m_pivot_x][dY - m_pivot_y].m_object_id == object_id) {
					m_data[dX - m_pivot_x][dY - m_pivot_y].m_chat_msg = index;
					return true;
				}
				if (m_data[dX - m_pivot_x][dY - m_pivot_y].m_dead_object_id == object_id) {
					m_data[dX - m_pivot_x][dY - m_pivot_y].m_dead_chat_msg = index;
					return true;
				}
			}
	}

	for (dX = 0; dX < MapDataSizeX; dX++)
		for (dY = 0; dY < MapDataSizeY; dY++) {

			if (m_data[dX][dY].m_object_id == object_id) {
				m_data[dX][dY].m_chat_msg = index;
				return true;
			}
			if (m_data[dX][dY].m_dead_object_id == object_id) {
				m_data[dX][dY].m_dead_chat_msg = index;
				return true;
			}
		}

	return false;
}

void CMapData::clear_chat_msg(short sX, short sY)
{
	m_game->get_floating_text().clear(m_data[sX - m_pivot_x][sY - m_pivot_y].m_chat_msg);
	m_data[sX - m_pivot_x][sY - m_pivot_y].m_chat_msg = 0;
}

void CMapData::clear_dead_chat_msg(short sX, short sY)
{
	m_data[sX - m_pivot_x][sY - m_pivot_y].m_dead_chat_msg = 0;
}

bool CMapData::get_owner(short sX, short sY, std::string& name, short* owner_type, hb::shared::entity::PlayerStatus* owner_status, uint16_t* object_id, short* npc_config_id)
{
	int dX, dY;

	if ((sX < m_pivot_x) || (sX > m_pivot_x + MapDataSizeX) ||
		(sY < m_pivot_y) || (sY > m_pivot_y + MapDataSizeY)) {
		name.clear();
		return false;
	}

	dX = sX - m_pivot_x;
	dY = sY - m_pivot_y;

	*owner_type = m_data[dX][dY].m_owner_type;
	name = m_data[dX][dY].m_owner_name;
	*owner_status = m_data[dX][dY].m_status;
	*object_id = m_data[dX][dY].m_object_id;
	if (npc_config_id) *npc_config_id = m_data[dX][dY].m_npc_config_id;

	return true;
}

bool CMapData::set_dynamic_object(short sX, short sY, uint16_t id, short type, bool is_event)
{
	int dX, dY, prev_type;

	if ((sX < m_pivot_x) || (sX >= m_pivot_x + MapDataSizeX) ||
		(sY < m_pivot_y) || (sY >= m_pivot_y + MapDataSizeY))
	{
		return false;
	}

	dX = sX - m_pivot_x;
	dY = sY - m_pivot_y;

	prev_type = m_data[dX][dY].m_dynamic_object_type;

	m_data[dX][dY].m_dynamic_object_type = type;
	m_data[dX][dY].m_dynamic_object_frame = rand() % 5;
	m_data[dX][dY].m_dynamic_object_time = GameClock::get_time_ms();

	m_data[dX][dY].m_dynamic_object_data_1 = 0;
	m_data[dX][dY].m_dynamic_object_data_2 = 0;
	m_data[dX][dY].m_dynamic_object_data_3 = 0;
	m_data[dX][dY].m_dynamic_object_data_4 = 0;

	switch (type) {
	case 0:
		if (prev_type == dynamic_object::Fire)
		{
			m_game->m_effect_manager->add_effect(EffectType::RED_CLOUD_PARTICLES, (m_pivot_x + dX) * 32, (m_pivot_y + dY) * 32, 0, 0, 0, 0);
			m_game->m_effect_manager->add_effect(EffectType::RED_CLOUD_PARTICLES, (m_pivot_x + dX) * 32 + (10 - (rand() % 20)), (m_pivot_y + dY) * 32 + (20 - (rand() % 40)), 0, 0, 0, 0);
			m_game->m_effect_manager->add_effect(EffectType::RED_CLOUD_PARTICLES, (m_pivot_x + dX) * 32 + (10 - (rand() % 20)), (m_pivot_y + dY) * 32 + (20 - (rand() % 40)), 0, 0, 0, 0);
			m_game->m_effect_manager->add_effect(EffectType::RED_CLOUD_PARTICLES, (m_pivot_x + dX) * 32 + (10 - (rand() % 20)), (m_pivot_y + dY) * 32 + (20 - (rand() % 40)), 0, 0, 0, 0);
		}
		else if ((prev_type == dynamic_object::PCloudBegin) || (prev_type == dynamic_object::PCloudLoop))
		{
			m_data[dX][dY].m_dynamic_object_type = dynamic_object::PCloudEnd;
			m_data[dX][dY].m_dynamic_object_frame = 0;
			m_data[dX][dY].m_dynamic_object_time = GameClock::get_time_ms();
		}
		break;

	case dynamic_object::Fish:
		m_data[dX][dY].m_dynamic_object_data_1 = (rand() % 40) - 20;
		m_data[dX][dY].m_dynamic_object_data_2 = (rand() % 40) - 20;
		m_data[dX][dY].m_dynamic_object_data_3 = (rand() % 10) - 5;
		m_data[dX][dY].m_dynamic_object_data_4 = (rand() % 10) - 5;
		break;

	case dynamic_object::PCloudBegin:
		if (is_event == false)
		{
			m_data[dX][dY].m_dynamic_object_type = dynamic_object::PCloudLoop;
			m_data[dX][dY].m_dynamic_object_frame = rand() % 8;
		}
		else m_data[dX][dY].m_dynamic_object_frame = -1 * (rand() % 8);
		break;

	case dynamic_object::AresdenFlag1:
		m_data[dX][dY].m_dynamic_object_frame = (rand() % 4);
		break;

	case dynamic_object::ElvineFlag1:
		m_data[dX][dY].m_dynamic_object_frame = 4 + (rand() % 4);
		break;
	}
	return true;
}

void CMapData::get_owner_status_by_object_id(uint16_t object_id, char* owner_type, direction* dir, hb::shared::entity::PlayerAppearance* appearance, hb::shared::entity::PlayerStatus* status, std::string& name)
{
	int iX, iY;
	for (iX = 0; iX < MapDataSizeX; iX++)
		for (iY = 0; iY < MapDataSizeY; iY++)
			if (m_data[iX][iY].m_object_id == object_id)
			{
				*owner_type = (char)m_data[iX][iY].m_owner_type;
				*dir = m_data[iX][iY].m_animation.m_dir;
				*appearance = m_data[iX][iY].m_appearance;
				*status = m_data[iX][iY].m_status;
				name = m_data[iX][iY].m_owner_name;
				return;
			}
}
