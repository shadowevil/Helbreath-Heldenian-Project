#pragma once

#include <cstdint>
#include "common_types.h"

// ---------------------------------------------------------------
// Floating text category enums
// ---------------------------------------------------------------

enum class chat_text_type : uint8_t {
	player_chat
};

enum class damage_text_type : uint8_t {
	Small,      // <12 pts  - small sprite font
	Medium,     // 12-39 pts, Immune, Failed - medium sprite font
	Large,      // 40+ pts, Critical! - large sprite font
};

enum class notify_text_type : uint8_t {
	skill_change,    // "+2% Mining" - yellow, delayed 650ms
	magic_cast_name,  // "Fire Ball!" - red large sprite font, as English 3.82
	LevelUp,        // "Level up!" - large sprite font
	enemy_kill,      // "Enemy Kill!" - large sprite font
};

// ---------------------------------------------------------------
// Animation parameters for each floating text type
// ---------------------------------------------------------------

struct AnimParams {
	uint32_t m_lifetime_ms;    // Total display duration
	uint32_t m_show_delay_ms;   // Delay before visible (0 = instant)
	int m_start_offset_y;        // Starting Y offset above entity foot (pixels)
	int m_rise_pixels;          // Total upward rise distance
	int m_rise_duration_ms;      // Time to reach final position
	int m_font_offset;          // Offset from SprFont3_0 (0=large, 1=medium, 2=small)
	hb::shared::render::Color m_color;              // Text color
	bool m_use_sprite_font;      // true = sprite font, false = renderer text
	// 3.82's default iLoc: the rise holds 32 ms past its full height, then settles back 1 px (10, then 9 after 352 ms)
	bool m_settle_back = false;
};

// ---------------------------------------------------------------
// Parameter tables (constexpr)
// ---------------------------------------------------------------

// Heights, rises and timings are 3.82's DrawChatMsgBox by message type (HH-0164): every text sits 65 px above the
// anchor plus its rise (iLoc). The default types (chat 1, skill 20, spell shout 41/42) rise 10 px over 320 ms (t >> 5)
// and settle back to 9; the sprite-font types (damage 21-23) rise 10 px over 80 ms (t >> 3). Lifetimes are
// ReleaseTimeoverChatMsg's: 4000 ms for types 1-20, 500 for 21-40, 2000 for 41-60.
namespace FloatingTextParams {

inline constexpr AnimParams Chat[] = {
	// player_chat: type 1, white renderer text; 18 px higher per 160 px of width (floating_text_manager)
	{ 4000, 0, 65, 10, 320, 0, GameColors::UIWhite, false, true },
};

inline constexpr AnimParams Damage[] = {
	// Small:  type 21, sprite font (small)
	{ 500, 0, 65, 10, 80, 2, GameColors::UIDmgYellow, true },
	// Medium: type 22, sprite font (medium); also "* Failed! *"
	{ 500, 0, 65, 10, 80, 1, GameColors::UIDmgYellow, true },
	// Large:  type 23, sprite font (large)
	{ 500, 0, 65, 10, 80, 0, GameColors::UIDmgYellow, true },
};

inline constexpr AnimParams Notify[] = {
	// skill_change: type 20, yellow renderer text, hidden for 650 ms and gone 4000 ms after it was added
	{ 3350, 650, 65, 10, 320, 0, GameColors::UIDmgYellow, false, true },
	// magic_cast_name: type 41, red large sprite font over its two-point shadow (the ASCII path); drawn by its own
	// branch, not the sprite-font block
	{ 2000, 0, 65, 10, 320, 0, GameColors::Red4x, false, true },
	// LevelUp: type 23 ("Level up!"), sprite font (large), 500 ms like the damage numbers
	{ 500, 0, 65, 10, 80, 0, GameColors::UIDmgYellow, true },
	// enemy_kill: not a 3.82 floating text; drawn like type 23, kept on screen 2 s
	{ 2000, 0, 65, 10, 80, 0, GameColors::UIDmgYellow, true },
};

} // namespace FloatingTextParams
