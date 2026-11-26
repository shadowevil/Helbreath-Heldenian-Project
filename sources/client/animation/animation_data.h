// animation_data.h: animation clips per entity kind, one schema for players and NPCs (HH-0140, d-042).
//
// The clips are presentation data, loaded from contents/animations.json (source: staged/client/contents/), so they can
// be tuned without a code change. Gameplay timing stays in the shared action table (game/action/action_def.h); the
// player clips start out equal to it.
//
// A kind names the owner types it covers and lists its actions. An owner type no kind lists uses the kind named
// "default"; players without a player kind keep the built-in clips of the shared action table. An action a kind does
// not list has no frames and no frame time: for an NPC it never advances, as the unset cells of the old NPC table did;
// for a player it plays stop, as PlayerAnim::from_action did.

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>
#include "../action_id_client.h"

namespace hb::client::animation
{

// Something a clip does when it reaches a frame (footstep, swing sound, effect spawn). Loaded and kept per clip; the
// animator reports the frames it crossed so a dispatcher can fire them (HH-0140 round 2).
struct frame_event
{
	int16_t frame = 0;
	std::string name;
	int32_t value = 0;
};

// One action of one kind.
struct clip
{
	int16_t max_frame = 0; // last frame index: the clip plays max_frame + 1 frames
	int16_t frame_ms = 0;  // base ms per frame before status modifiers; 0 never advances
	bool loop = false;     // wraps to frame 0 instead of finishing (no 3.82 action loops)
	std::vector<frame_event> events;
};

class library
{
public:
	static library& get();

	// Reads the file and replaces every clip. On a missing or malformed file it logs an error, keeps the clips it had
	// (before the first load: the built-in clips, players from the shared action table and NPCs from the old NPC table)
	// and returns false. May be called again to reload.
	bool load(const std::string& path);

	// The clip of an owner type's action. A player action with no clip (an empty cell or an id out of range) gets the
	// player's stop clip; otherwise an empty clip for an owner type or action out of range.
	[[nodiscard]] const clip& find(int owner_type, int action) const;

	using clip_table = std::array<std::array<clip, hb::client::config::TotalAction>, hb::client::config::TotalCharacters>;

private:
	library();

	clip_table m_clips{};
};

// The old NPC table (legacy_frame_table.cpp): the built-in NPC clips before a load or when animations.json cannot be
// read, and the Debug compare at load.
struct legacy_frame_cell
{
	short max_frame = 0;
	short frame_time = 0;
};
using legacy_frame_table = std::array<std::array<legacy_frame_cell, hb::client::config::TotalAction>,
	hb::client::config::TotalCharacters>;
void fill_legacy_frame_table(legacy_frame_table& frames);

} // namespace hb::client::animation
