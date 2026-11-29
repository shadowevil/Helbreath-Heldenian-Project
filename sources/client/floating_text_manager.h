#pragma once

#include <array>
#include <memory>
#include <string_view>
#include <cstdint>
#include "floating_text.h"
#include "game_constants.h"

class CMapData;
namespace hb::shared::render { class IRenderer; struct world_offset; }
namespace hb::client { class world_overlay_queue; }

class floating_text_manager {
public:
	/// <summary>Finds a free slot, binds the message to the tile and returns its index, or 0 when none is free.</summary>
	/// <tags>chat bubble, damage numbers, notify text</tags>
	int add_chat_text(std::string_view msg, uint32_t time, int object_id,
	                CMapData* map_data, short sX, short sY);
	int add_damage_text(damage_text_type eType, std::string_view msg, uint32_t time,
	                  int object_id, CMapData* map_data);
	int add_notify_text(notify_text_type eType, std::string_view msg, uint32_t time,
	                  int object_id, CMapData* map_data);

	/// <summary>Builds the damage message for a hit.</summary>
	/// <tags>damage numbers, combat, immune</tags>
	/// <param name="flags">A damage_flag: immune or magic failed means no number is shown.</param>
	int add_damage_from_value(int damage, uint8_t flags, bool last_hit, uint32_t time,
	                       int object_id, CMapData* map_data);

	void remove_by_object_id(int object_id);
	void release_expired(uint32_t time);
	void clear(int index);
	void clear_all();

	/// <summary>Queues every message anchored inside the bounds (world-target pixels) for the world_overlay layer.</summary>
	void queue_visible(short min_x, short min_y, short max_x, short max_y,
	                   hb::client::world_overlay_queue& queue) const;
	void draw_single(int index, short sX, short sY,
	                uint32_t cur_time, hb::shared::render::IRenderer* renderer);

	floating_text* get(int index);
	/// <summary>Moves a message to the anchor as drawn now, with its on-screen shift, so a bubble lands where its entity's name does.</summary>
	/// <tags>chat bubble, world overlay, entity name</tags>
	/// <remarks>The shift is world_overlay_queue::shift_now (HH-0141).</remarks>
	void update_position(int index, short sX, short sY, hb::shared::render::world_offset shift);

	/// <summary>True when the slot is occupied and holds a message for object_id.</summary>
	bool is_valid(int index, int object_id) const;
	bool is_occupied(int index) const;

private:
	static constexpr int max_messages = game_limits::max_chat_msgs;

	int find_free_slot() const;
	int bind_to_tile(int index, int object_id, CMapData* map_data, short sX, short sY);
	void draw_message(const floating_text& msg, short sX, short sY,
	                 uint32_t cur_time, hb::shared::render::IRenderer* renderer);

	std::array<std::unique_ptr<floating_text>, max_messages> m_messages;
};
