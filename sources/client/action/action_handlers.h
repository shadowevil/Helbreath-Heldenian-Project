// action_handlers.h: the client's row per action (HH-0265 C5, the action-handler registry).
//
// The shared row (game/action/action_def.h) holds what both sides agree on; this row holds what only the client does
// with an action: which renderer function draws an entity performing it, whether the focus highlight redraws it, how
// the client reacts when an entity update carries it, and whether a polymorphed player may send it. The draw and event
// bodies stay where they are (CPlayerRenderer, CNpcRenderer, CGame); the rows only pick them.
//
// The fields are member pointers, so this header includes the classes they point into: MSVC picks a member pointer's
// size from the complete class, and every file must see the same one.

#pragma once

#include <cstdint>
#include "../game.h"
#include "../npc_renderer.h"
#include "../player_renderer.h"
#include "sprite_types.h"

namespace hb::client::action
{

using player_draw_fn = hb::shared::sprite::BoundRect (CPlayerRenderer::*)(int indexX, int indexY, int sX, int sY,
	bool trans, uint32_t time);
using npc_draw_fn = hb::shared::sprite::BoundRect (CNpcRenderer::*)(int indexX, int indexY, int sX, int sY,
	bool trans, uint32_t time);
using event_fn = void (CGame::*)(const entity_event& ev);

struct action_handler
{
	int id; // hb::shared::action::Type value

	// Draws a player or an NPC performing the action. nullptr = not drawn (NullAction). Both are set or neither.
	player_draw_fn draw_player;
	npc_draw_fn draw_npc;

	// The focus highlight (the entity under the cursor) is redrawn with the same draw. GetItem never was (3.82).
	bool draws_focus;

	// After set_owner placed the entity: the client's reaction to an entity performing the action (cast name,
	// damage text, the local player's hit lock). nullptr = none.
	event_fn on_event;

	// A player type above 6 (a polymorph) may send it; one that may not is turned into stop before it is sent.
	bool polymorph_ok;
};

// The row for an action id, or nullptr: ids with no row (ObjectDead, MsgType values, unknown ids) draw nothing, react
// with nothing and are not refused to a polymorph.
[[nodiscard]] const action_handler* find_handler(int action);

} // namespace hb::client::action
