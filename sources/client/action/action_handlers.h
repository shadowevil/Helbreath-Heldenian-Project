// action_handlers.h: the client's row per action (HH-0265 C5, the action-handler registry).
//
// The shared row (game/action/action_def.h) holds what both sides agree on; this row holds what only the client does
// with an action: how the local player performs it as a command, which renderer function draws an entity performing
// it, whether the focus highlight redraws it, how the client reacts when an entity update carries it, and whether a
// polymorphed player may send it. The commands are in action_handlers.cpp, the reactions in entity_updates.cpp and the
// draws in CPlayerRenderer and CNpcRenderer; the rows only pick them.
//
// The draws are member pointers, so this header includes the classes they point into: MSVC picks a member pointer's
// size from the complete class, and every file must see the same one.

#pragma once

#include <cstdint>
#include "../game.h"
#include "../entity_updates.h"
#include "../npc_renderer.h"
#include "../player_renderer.h"
#include "sprite_types.h"

namespace hb::client::action
{

using player_draw_fn = hb::shared::sprite::BoundRect (CPlayerRenderer::*)(int indexX, int indexY, int sX, int sY,
	bool trans, uint32_t time);
using npc_draw_fn = hb::shared::sprite::BoundRect (CNpcRenderer::*)(int indexX, int indexY, int sX, int sY,
	bool trans, uint32_t time);
using event_fn = void (*)(CGame* game, const entity_event& ev);
using execute_fn = void (*)(CGame* game, uint16_t action_type);

struct action_handler
{
	int id; // hb::shared::action::Type value

	// process_motion_commands runs it for the local player's current command, after the shared checks (dead, locked,
	// in flight, polymorph, knockback): checks, turn, send, predict, set_owner, begin, in the block's own order.
	// nullptr = the command does nothing there (stop, the reactions, NullAction).
	execute_fn execute;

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

/// <summary>The row for an action id, or nullptr: ids with no row (ObjectDead, MsgType values, unknown
/// ids) draw nothing, react with nothing and are not refused to a polymorph.</summary>
/// <tags>action table, polymorph</tags>
[[nodiscard]] const action_handler* find_handler(int action);

/// <summary>Runs the player's pending command: checks it may go (alive, no teleport, not too many in flight, polymorph allows it), applies a knockback, then calls the command's action handler.</summary>
/// <tags>motion, command, knockback, teleport, polymorph, action handler</tags>
/// <remarks>Nothing moves during an active teleport: the player could walk off the teleport tile or send stale movement to the server.</remarks>
void process_motion_commands(CGame* game, uint16_t action_type);

} // namespace hb::client::action
