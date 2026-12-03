// action_pipeline.h: the one path a player's motion request takes on the server (HH-0132, P1a of the
// action-system overhaul).
//
// validate -> resolve -> reply -> begin -> emit:
//   validate  whitelist the action, then the one timing gate: the server-clock budget (action_state). The client's
//             time_ms is not read (HH-0202). A timing failure refuses that one request with MotionReject and the wait
//             until the budget admits again; only gross abuse disconnects.
//   resolve   the existing per-action handlers. Resolution is instant (3.82 feel).
//   reply     exactly one reply per request (motion_reply.h): the confirm (a step's MoveConfirm comes from the
//             move handler), or a reject when the handler refused or could not run the request.
//   begin     charge the accepted action to the budget. It comes after resolve because resolution is instant and
//             only an action the handler accepted is charged; a later phase with delayed resolution moves it.
//   emit      the reaction events (action_started, then moved when the tile changed; reactions.h), the one
//             motion broadcast (broadcast.h) with what ran around it in 3.82, then the post-steps (killed check,
//             clock records).
//
// NPCs come in through npc_move and npc_attack (HH-0135, P4): begin -> emit -> resolve, never refused. When an NPC
// acts stays with its AI tick (CEntityManager::process_entities: m_action_time from the NPC config table, its dice
// spread and the Ice slow-down, unchanged); the AI decides what it does and asks here. Each call emits
// action_started (and moved), sends the one motion broadcast, then resolves in the 3.82 order: an NPC's swing is
// broadcast before its damage lands.
//
// Every reply echoes the request's seq, and every refusal is one MotionReject with its motion_reject reason
// (packet_motion.h). Unlike 3.82, a request the server could not run (unknown action, bad direction) gets a
// MotionReject instead of no reply. A killed or loading player's requests, and a request shorter than its struct,
// stay unanswered (client_motion_handler).

#pragma once

#include <cstdint>
#include "direction_helpers.h"
#include <cstddef>
#include "game/action/action_result.h"

class CGame;

namespace hb::server::action
{

// A CommandMotion request as the client sent it.
struct motion_request
{
	int action;                              // hb::shared::action::Type
	uint16_t seq;                            // the client's request number, echoed in the reply
	short x, y;                              // where the client says the player stands
	hb::shared::direction::direction dir;
	short dx, dy;                            // attack target tile (Attack, AttackMove)
	short type;                              // attack type (Attack, AttackMove)
	uint16_t target_id;                      // attack target object id (Attack, AttackMove)
	short magic_type;                        // the spell (Magic)
};

// client_motion_move_handler's answer when the step was blocked (besides 0 could not run, 1 accepted, 2 position
// desync). The pipeline then sends the reject and the NullAction broadcast (motion_reply::reject_step).
constexpr int move_blocked = 3;

/// <summary>Runs one request for client_h, which must exist, be initialised and be alive.</summary>
/// <tags>motion, action budget</tags>
/// <remarks>client_h may be disconnected on return (socket error, gross abuse).</remarks>
void handle_motion(CGame& game, int client_h, motion_request request);

// What an NPC attack does after its broadcast.
namespace npc_resolve
{
	enum type : uint8_t
	{
		none,          // shown only: the effect already ran (mana collector, detector) or the caller runs it after
		attack_effect, // calculate_attack_effect on the target, attack_mode = attack_type
		magic,         // npc_magic_handler at the target tile with magic_type
	};
}

// An Attack motion the NPC AI decided on.
struct npc_attack_request
{
	short shown_x, shown_y;   // the tile the broadcast shows: the target or the tile the NPC faces
	short attack_type;        // 1 melee or a cast, 2 arrow, 20 ranged special: shown, and the attack mode
	npc_resolve::type resolve;
	short target_h = 0;       // attack_effect: the target
	char target_type = 0;
	short target_x = 0, target_y = 0; // attack_effect and magic: the target tile
	short magic_type = -1;    // magic: the spell
};

/// <summary>A swing or shot: calculate_attack_effect on the target at (target_x, target_y), shown at (shown_x, shown_y).</summary>
/// <tags>npc, attack</tags>
constexpr npc_attack_request npc_swing(short shown_x, short shown_y, short attack_type, short target_h, char target_type,
	short target_x, short target_y)
{
	return {shown_x, shown_y, attack_type, npc_resolve::attack_effect, target_h, target_type, target_x, target_y};
}

/// <summary>A cast: shown as an Attack of type 1 at (shown_x, shown_y), then the spell at (target_x, target_y).</summary>
/// <tags>npc, magic, attack</tags>
constexpr npc_attack_request npc_cast(short shown_x, short shown_y, short target_x, short target_y, short magic_type)
{
	return {shown_x, shown_y, 1, npc_resolve::magic, 0, 0, target_x, target_y, magic_type};
}

/// <summary>Builds an NPC attack request that is shown only, with no swing or spell resolved.</summary>
/// <tags>npc, attack</tags>
constexpr npc_attack_request npc_show(short shown_x, short shown_y, short attack_type)
{
	return {shown_x, shown_y, attack_type, npc_resolve::none};
}

/// <summary>Steps npc_h one tile toward dir; the AI has picked a free tile (get_next_move_dir).</summary>
/// <tags>npc, motion</tags>
/// <remarks>npc_h must exist.</remarks>
void npc_move(CGame& game, int npc_h, hb::shared::direction::direction dir);

/// <summary>Shows the NPC's attack, then resolves it.</summary>
/// <tags>npc, attack</tags>
/// <remarks>npc_h must exist.</remarks>
void npc_attack(CGame& game, int npc_h, const npc_attack_request& request);

/// <summary>Knocks npc_h one tile toward dir (a hit's reaction, not an AI motion: moved only, no action_started), shown as a Move as in 3.82.</summary>
/// <tags>npc, knockback</tags>
/// <remarks>The caller has checked the tile is free and keeps its own dice picks. npc_h must exist.</remarks>
void npc_knockback(CGame& game, int npc_h, hb::shared::direction::direction dir);

} // namespace hb::server::action

namespace hb::server::action
{

void client_motion_handler(CGame& game, int client_h, char* data, std::size_t msg_size);

/// <summary>Returns 0 (could not run), 1 (moved, MoveConfirm with seq sent), 2 (position desync) or hb::server::action::move_blocked with blocked_reason set; the action pipeline sends the reject.</summary>
/// <tags>movement, desync, move confirm, action pipeline</tags>
int client_motion_move_handler(CGame& game, int client_h, uint16_t seq, short sX, short sY, hb::shared::direction::direction dir, char move_type, hb::shared::action::motion_reject::type& blocked_reason);

int  client_motion_stop_handler(CGame& game, int client_h, short sX, short sY, hb::shared::direction::direction dir);

} // namespace hb::server::action
