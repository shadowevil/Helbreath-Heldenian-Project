#include "action_handlers.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <utility>
// The server folder is not on the Visual Studio include path: its headers are reached relative to this file.
#include "../game.h"
#include "../client.h"
#include "../combat_manager.h"
#include "../item_manager.h"
#include "../magic_manager.h"
#include "action_state.h"
#include "game/action/action_def.h"
#include "magic_types.h"
#include "action_pipeline.h"
#include "../map.h"
#include "net_messages.h"
#include "../common_types.h"
#include "../skill_manager.h"
#include "../status_effect_manager.h"
#include "../dynamic_object_manager.h"
#include "../mining_manager.h"
#include "../entity_manager.h"
#include "../war_manager.h"
#include "../loot_manager.h"
#include "log.h"
#include "object_id_range.h"
#include "../time_utils.h"
#include "../random_util.h"
#include "../player_progression.h"

namespace hb::server::action
{

namespace Type = hb::shared::action::Type;
namespace motion_reject = hb::shared::action::motion_reject;

// ---- Gates

/// <summary>Admits a DamageMove only when it matches a knockback the server sent, and refuses it otherwise.</summary>
/// <tags>knockback, motion, illusion</tags>
/// <remarks>A DamageMove is the client playing a knockback the server sent; on its own it would be a free step. Under illusion movement now the steps also count reversed, because the effect may have started since the knockback.</remarks>
bool claim_knockback(CClient& client, const motion_request& request, uint32_t now, gate_refusal& refusal)
{
	const bool illusion_now = client.m_magic_effect_status[hb::shared::magic::Confuse] == illusion_movement;
	switch (client.m_action_state.take_knockback(request.dir, illusion_now, now))
	{
	case action_state::knockback_claim::taken:
		return true;
	case action_state::knockback_claim::none_pending:
		refusal = {motion_reject::knockback_invalid, "no_knockback_pending"};
		return false;
	case action_state::knockback_claim::wrong_dir:
		refusal = {motion_reject::knockback_invalid, "knockback_wrong_dir"};
		return false;
	}
	return true;
}

// ---- Resolvers: the existing handlers. The move handler's move_type: 1 run, 2 walk, 0 a move it does not price.

int resolve_stop(CGame& game, int client_h, motion_request& request, motion_reject::type&)
{
	return hb::server::action::client_motion_stop_handler(game, client_h, request.x, request.y, request.dir);
}

int resolve_run(CGame& game, int client_h, motion_request& request, motion_reject::type& blocked_reason)
{
	return hb::server::action::client_motion_move_handler(game, client_h, request.seq, request.x, request.y, request.dir, 1, blocked_reason);
}

int resolve_walk(CGame& game, int client_h, motion_request& request, motion_reject::type& blocked_reason)
{
	return hb::server::action::client_motion_move_handler(game, client_h, request.seq, request.x, request.y, request.dir, 2, blocked_reason);
}

/// <summary>Resolves a DamageMove or AttackMove, the moves the budget does not price.</summary>
/// <tags>motion, attack move, knockback</tags>
int resolve_unpriced_move(CGame& game, int client_h, motion_request& request, motion_reject::type& blocked_reason)
{
	return hb::server::action::client_motion_move_handler(game, client_h, request.seq, request.x, request.y, request.dir, 0, blocked_reason);
}

int resolve_attack(CGame& game, int client_h, motion_request& request, motion_reject::type&)
{
	game.m_combat_manager->check_attack_type(client_h, &request.type);
	return hb::server::action::client_motion_attack_handler(game, client_h, request.x, request.y, request.dx, request.dy, request.type,
		request.dir, request.target_id);
}

int resolve_get_item(CGame& game, int client_h, motion_request& request, motion_reject::type&)
{
	return game.m_item_manager->client_motion_get_item_handler(client_h, request.x, request.y, request.dir);
}

int resolve_magic(CGame& game, int client_h, motion_request& request, motion_reject::type&)
{
	return game.m_magic_manager->client_motion_magic_handler(client_h, request.x, request.y, request.dir);
}

// ---- Before the broadcast

/// <summary>Spends one of the player's super attack count when the attack type is 20 or higher.</summary>
/// <tags>super attack, critical, attack</tags>
void spend_super_attack(CGame& game, int client_h, CClient& client, const motion_request& request)
{
	if (request.type >= 20)
	{
		client.m_super_attack_left = std::max(client.m_super_attack_left - 1, 0);
		game.send_notify_msg(0, client_h, hb::shared::net::Notify::SuperAttackLeft, 0, 0, 0, 0);
	}
}

/// <summary>Pauses magic and records the precast so one spell release may follow it (action_state::take_precast).</summary>
/// <tags>magic, precast, spell</tags>
void pause_magic(CGame&, int, CClient& client, const motion_request& request)
{
	client.m_magic_pause_time = true;
	client.m_action_state.note_precast(request.magic_type, client.m_map_index, client.m_x, client.m_y);
}

// ---- After the broadcast

/// <summary>Lands a swing from the tile the dash reached.</summary>
/// <tags>dash, attack, motion</tags>
/// <remarks>Its answer is ignored: the dash's MoveConfirm is the one reply, and a swing that cannot land draws no reject. It is always a plain swing, whatever type the client sent, as 2.20 forced (wType = 1, "a dash clears the critical flag"): no critical, no bow reach, no count spent (HH-0270 C1).</remarks>
void land_dash_swing(CGame& game, int client_h, const motion_request& request)
{
	constexpr short plain_swing = 1;
	const CClient* client = game.m_client_list[client_h];
	if (client != nullptr)
	{
		hb::server::action::client_motion_attack_handler(game, client_h, client->m_x, client->m_y, request.dx, request.dy, plain_swing,
			request.dir, request.target_id, true);
	}
}

/// <summary>Raises m_spell_count from -1 to 0 so a new precast clears an interrupted one (reactions.cpp interrupt_casting), as 3.82's count up and back down did.</summary>
/// <tags>magic, spell count, precast</tags>
/// <remarks>Its client-clock "speed cast" warn is gone: the budget times Magic.</remarks>
void settle_spell_count(CGame& game, int client_h, const motion_request&)
{
	CClient* client = game.m_client_list[client_h];
	if (client != nullptr)
	{
		client->m_spell_count = std::max(client->m_spell_count, 0);
	}
}

// ---- Broadcast values

/// <summary>Builds the Attack broadcast values: the target tile and the attack type.</summary>
motion_payload attack_payload(const CClient&, const motion_request& request)
{
	return {request.dx, request.dy, request.type};
}

/// <summary>Builds the Magic broadcast values: the spell.</summary>
/// <remarks>3.82's fixed second value of 10 never reached the client's drawing and left the wire (HH-0207).</remarks>
motion_payload magic_payload(const CClient&, const motion_request& request)
{
	return {request.magic_type, 0, 0};
}

/// <summary>Builds the DamageMove broadcast values: the damage that knocked the player back.</summary>
motion_payload damage_move_payload(const CClient& client, const motion_request&)
{
	return {client.m_last_damage, 0, 0};
}

// The eight client motion requests. Which actions damage cuts short comes from the shared table
// (action_def::interruptible). A DamageMove is bounded by the knockbacks the server sent instead (its gate).
// AttackMove has no payload (the old payload_routes had no row for it): its broadcast carries zeros.
constexpr auto handlers = std::to_array<action_handler>({
	//  id               gate             resolve                before              after               payload              kill   charge failed  confirm
	{ Type::stop,       nullptr,         resolve_stop,          nullptr,            nullptr,            nullptr,             false, false,         true  },
	{ Type::Run,        nullptr,         resolve_run,           nullptr,            nullptr,            nullptr,             true,  true,          false },
	{ Type::Move,       nullptr,         resolve_walk,          nullptr,            nullptr,            nullptr,             true,  true,          false },
	{ Type::DamageMove, claim_knockback, resolve_unpriced_move, nullptr,            nullptr,            damage_move_payload, true,  false,         false },
	{ Type::AttackMove, nullptr,         resolve_unpriced_move, nullptr,            land_dash_swing,    nullptr,             true,  true,          false },
	{ Type::Attack,     nullptr,         resolve_attack,        spend_super_attack, nullptr,            attack_payload,      false, false,         true  },
	{ Type::GetItem,    nullptr,         resolve_get_item,      nullptr,            nullptr,            nullptr,             false, false,         true  },
	{ Type::Magic,      nullptr,         resolve_magic,         pause_magic,        settle_spell_count, magic_payload,       false, false,         true  },
});

constexpr const action_handler* find_in_table(int action)
{
	for (const action_handler& row : handlers)
	{
		if (row.id == action)
		{
			return &row;
		}
	}
	return nullptr;
}

// ------------------------------------------------------------------------
// Regression checks: each row equals the switch or route it replaced (HH-0265 C3, 2026-11-28).
// ------------------------------------------------------------------------

/// <summary>True for the shared actions only the server sends: Damage, Dying and NullAction.</summary>
constexpr bool server_only(int action)
{
	return action == Type::Damage || action == Type::Dying || action == Type::NullAction;
}

/// <summary>True when every shared action is either requestable with one resolving row or server-only with none, and every row is a shared action.</summary>
constexpr bool covers_shared_table()
{
	for (const hb::shared::action::action_def& def : hb::shared::action::action_defs)
	{
		const action_handler* row = find_in_table(def.id);
		if (server_only(def.id) ? row != nullptr : (row == nullptr || row->resolve == nullptr))
		{
			return false;
		}
	}
	for (const action_handler& row : handlers)
	{
		if (hb::shared::action::find_def(row.id) == nullptr || find_in_table(row.id) != &row)
		{
			return false;
		}
	}
	return true;
}

/// <summary>True when a row's steps read the attack fields (dx, dy, type, target_id).</summary>
constexpr bool reads_attack_fields(const action_handler& row)
{
	return row.resolve == resolve_attack || row.before == spend_super_attack || row.after == land_dash_swing ||
		row.payload == attack_payload;
}

constexpr bool reads_magic_fields(const action_handler& row)
{
	return row.before == pause_magic || row.payload == magic_payload;
}

/// <summary>True when every row that reads the attack fields has the attack request shape and every row that reads magic_type has the magic shape.</summary>
/// <remarks>The request fields a step reads must be ones client_motion_handler parsed; otherwise they stay zero (an AttackMove with the plain shape would swing at 0,0).</remarks>
constexpr bool shapes_match_readers()
{
	namespace shape = hb::shared::action::request_shape_kind;
	for (const action_handler& row : handlers)
	{
		const hb::shared::action::action_def* def = hb::shared::action::find_def(row.id);
		if (def == nullptr)
		{
			return false;
		}
		if (reads_attack_fields(row) && def->request_shape != shape::attack)
		{
			return false;
		}
		if (reads_magic_fields(row) && def->request_shape != shape::magic)
		{
			return false;
		}
	}
	return true;
}

using gate_fn = decltype(action_handler::gate);
using resolve_fn = decltype(action_handler::resolve);
using before_fn = decltype(action_handler::before);
using after_fn = decltype(action_handler::after);
using payload_fn = decltype(action_handler::payload);

constexpr bool row_is(int action, gate_fn gate, resolve_fn resolve, before_fn before, after_fn after,
	payload_fn payload, bool kill_check, bool charge_failed, bool confirm)
{
	const action_handler* row = find_in_table(action);
	return row != nullptr && row->gate == gate && row->resolve == resolve && row->before == before &&
		row->after == after && row->payload == payload && row->kill_check == kill_check &&
		row->charge_failed == charge_failed && row->confirm == confirm;
}

static_assert(handlers.size() == 8);
static_assert(covers_shared_table());
static_assert(shapes_match_readers());
static_assert(find_in_table(-1) == nullptr);
// The old motion_routes flags, resolve() cases, emit_accepted switches and payload_routes.
static_assert(row_is(Type::stop,       nullptr,         resolve_stop,          nullptr,            nullptr,            nullptr,             false, false, true));
static_assert(row_is(Type::Run,        nullptr,         resolve_run,           nullptr,            nullptr,            nullptr,             true,  true,  false));
static_assert(row_is(Type::Move,       nullptr,         resolve_walk,          nullptr,            nullptr,            nullptr,             true,  true,  false));
static_assert(row_is(Type::DamageMove, claim_knockback, resolve_unpriced_move, nullptr,            nullptr,            damage_move_payload, true,  false, false));
static_assert(row_is(Type::AttackMove, nullptr,         resolve_unpriced_move, nullptr,            land_dash_swing,    nullptr,             true,  true,  false));
static_assert(row_is(Type::Attack,     nullptr,         resolve_attack,        spend_super_attack, nullptr,            attack_payload,      false, false, true));
static_assert(row_is(Type::GetItem,    nullptr,         resolve_get_item,      nullptr,            nullptr,            nullptr,             false, false, true));
static_assert(row_is(Type::Magic,      nullptr,         resolve_magic,         pause_magic,        settle_spell_count, magic_payload,       false, false, true));

const action_handler* find_handler(int action)
{
	return find_in_table(action);
}

} // namespace hb::server::action

namespace hb::server::action
{

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;
namespace sock = hb::shared::net::socket;
namespace dynamic_object = hb::shared::dynamic_object;

int client_motion_attack_handler(CGame& game, int client_h, short sX, short sY, short dX, short dY, short type, direction dir, uint16_t target_object_id, bool is_dash)
{
	uint32_t time, exp;
	int     tdX = 0, tdY = 0;
	short   owner;
	char    owner_type;
	bool    near_attack = false, var_AC = false;
	short item_index;
	int tX, tY, err, st_x, st_y;

	if (game.m_client_list[client_h] == 0) return 0;
	if ((dir <= 0) || (dir > 8))       return 0;
	if (game.m_client_list[client_h]->m_is_init_complete == false) return 0;
	if (game.m_client_list[client_h]->m_is_killed) return 0;

	time = GameClock::GetTimeMS();
	game.m_client_list[client_h]->m_last_action_time = time;
	// The swing rate is gated by the action pipeline's server-clock budget (action/action_pipeline.cpp).

	if ((target_object_id != 0) && (type != 2)) {
		if (target_object_id < MaxClients) {
			if (game.m_client_list[target_object_id] != 0) {
				tdX = game.m_client_list[target_object_id]->m_x;
				tdY = game.m_client_list[target_object_id]->m_y;
			}
		}
		else if (hb::shared::object_id::IsNpcID(target_object_id) && (hb::shared::object_id::ToNpcIndex(target_object_id) < MaxNpcs)) {
			if (game.m_npc_list[hb::shared::object_id::ToNpcIndex(target_object_id)] != 0) {
				tdX = game.m_npc_list[hb::shared::object_id::ToNpcIndex(target_object_id)]->m_x;
				tdY = game.m_npc_list[hb::shared::object_id::ToNpcIndex(target_object_id)]->m_y;
			}
		}

		game.m_map_list[game.m_client_list[client_h]->m_map_index]->get_owner(&owner, &owner_type, dX, dY);
		if ((owner_type == hb::shared::owner_class::Npc) && (owner == hb::shared::object_id::ToNpcIndex(target_object_id))
			&& (game.m_npc_list[owner] != 0)) {
			tdX = game.m_npc_list[owner]->m_x;
			dX = tdX;
			tdY = game.m_npc_list[owner]->m_y;
			dY = tdY;
			near_attack = false;
			var_AC = true;
		}
		if (var_AC != true) {
			if ((tdX == dX) && (tdY == dY)) {
				near_attack = false;
			}
			else if ((abs(tdX - dX) <= 1) && (abs(tdY - dY) <= 1)) {
				dX = tdX;
				dY = tdY;
				near_attack = true;
			}
		}
	}

	if ((dX < 0) || (dX >= game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_size_x) ||
		(dY < 0) || (dY >= game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_size_y)) return 0;

	if ((sX != game.m_client_list[client_h]->m_x) || (sY != game.m_client_list[client_h]->m_y)) return 2;

	if (game.m_map_list[game.m_client_list[client_h]->m_map_index] != 0) {
		st_x = game.m_client_list[client_h]->m_x / 20;
		st_y = game.m_client_list[client_h]->m_y / 20;
		game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_temp_sector_info[st_x][st_y].player_activity++;

		switch (game.m_client_list[client_h]->m_side) {
		case 0: game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_temp_sector_info[st_x][st_y].neutral_activity++; break;
		case 1: game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_temp_sector_info[st_x][st_y].aresden_activity++; break;
		case 2: game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_temp_sector_info[st_x][st_y].elvine_activity++;  break;
		}
	}

	// A melee swing (not a bow, not a critical) not aimed at a targeted NPC fails on a two-hand slot that names no item,
	// as before HH-0270.
	if ((type != 2) && (type < 20) && (var_AC == false)) {
		item_index = game.m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)];
		if ((item_index != -1) && (game.m_client_list[client_h]->m_item_list[item_index] == 0)) return 0;
	}
	// Facing the NPC the target id named on the aimed tile.
	if (var_AC)
	{
		const auto facing = CMisc::get_next_move_dir(sX, sY, dX, dY);
		if (facing != 0) dir = facing;
	}

	// Every swing is range-checked against the tile it lands on, a targeted NPC's included (HH-0270 C2: that case used
	// to call check_fly_space_available, which tested the attacker's own tile and so never refused). Out of reach the
	// swing still plays but does no damage (type 0), as in 2.20. Not logged: a target that stepped away trips it in
	// honest play.
	game.m_map_list[game.m_client_list[client_h]->m_map_index]->get_owner(&owner, &owner_type, dX, dY);
	if ((type != 0) && !game.m_combat_manager->in_swing_reach(client_h, type, dX, dY, owner, owner_type)) type = 0;

	game.m_skill_manager->clear_skill_using_status(client_h);
	game.m_map_list[game.m_client_list[client_h]->m_map_index]->clear_owner(0, client_h, hb::shared::owner_class::Player, sX, sY);
	game.m_map_list[game.m_client_list[client_h]->m_map_index]->set_owner(client_h, hb::shared::owner_class::Player, sX, sY);

	game.m_client_list[client_h]->m_dir = dir;

	exp = 0;
	game.m_map_list[game.m_client_list[client_h]->m_map_index]->get_owner(&owner, &owner_type, dX, dY);

	if (owner != 0) {
		if ((type != 0) && ((time - game.m_client_list[client_h]->m_recent_attack_time) > 100)) {
			if ((game.m_client_list[client_h]->m_is_processing_allowed == false) && (game.m_client_list[client_h]->m_is_inside_warehouse == false)
				&& (game.m_client_list[client_h]->m_is_inside_wizard_tower == false) && (game.m_client_list[client_h]->m_is_inside_own_town == false)) {

				uint32_t type1 = 0, type2, value1, value2;
				if (game.m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::RightHand)] != -1) {
					item_index = game.m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::RightHand)];
				}
				else if (game.m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)] != -1) {
					item_index = game.m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)];
				}
				else item_index = -1;

				if (item_index != -1 && game.m_client_list[client_h]->m_item_list[item_index] != 0) {
					if (game.m_client_list[client_h]->m_item_list[item_index]->m_instance.prefix_type != static_cast<uint8_t>(hb::shared::item::AttributePrefixType::None)) {
						type1 = static_cast<int>(game.m_client_list[client_h]->m_item_list[item_index]->m_instance.prefix_type);
						value1 = game.m_client_list[client_h]->m_item_list[item_index]->m_instance.prefix_value;
						type2 = static_cast<int>(game.m_client_list[client_h]->m_item_list[item_index]->m_instance.secondary_type);
						value2 = game.m_client_list[client_h]->m_item_list[item_index]->m_instance.secondary_value;
					}

					if (type1 == 2) {
						switch (owner_type) {
						case hb::shared::owner_class::Player:
							if (!game.m_client_list[owner]->m_is_poisoned && !game.m_combat_manager->check_resisting_poison_success(owner, owner_type))
							{
								game.m_client_list[owner]->m_is_poisoned = true;
								game.m_client_list[owner]->m_poison_level = value1 * game.m_prefix_multiplier[2];
								game.m_client_list[owner]->m_poison_time = time;
								game.m_status_effect_manager->set_poison_flag(owner, owner_type, true);
								game.send_notify_msg(0, owner, Notify::MagicEffectOn, hb::shared::magic::Poison, game.m_client_list[owner]->m_poison_level, 0, 0);
							}
							break;
						case hb::shared::owner_class::Npc:
							break;
						}
					}
				}

				item_index = game.m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)];
				if (item_index != -1 && game.m_client_list[client_h]->m_item_list[item_index] != 0) {
					if (game.m_client_list[client_h]->m_item_list[item_index]->m_id_num == 874) { // Directional bow
						// As 3.82 (iClientMotion_Attack_Handler): the walk covers steps 1 to 11 along the aim line and, on a
						// critical shot (type 20 and up), the four tiles beside each step (x +- 1, y +- 1). Those tiles are hit
						// without using an arrow; the aim tile is hit once after the walk and uses the one arrow of the shot,
						// normal or critical, at any distance. Unlike 3.82, each tile is hit once per shot: GetPoint2 repeats
						// the overshoot tile past the aim point, and side tiles of neighbouring steps overlap the line. The
						// shooter's own tile is never hit.
						constexpr int walk_steps = 11;
						std::array<std::pair<int, int>, walk_steps * 5> walked{};
						std::size_t walked_count = 0;
						const auto walk = [&](int x, int y)
						{
							if (((x == dX) && (y == dY)) || ((x == sX) && (y == sY))) return;
							const auto end = walked.begin() + walked_count;
							if (std::find(walked.begin(), end, std::pair{x, y}) == end) walked[walked_count++] = {x, y};
						};
						for (int i = 1; i <= walk_steps; i++) {
							err = 0;
							CMisc::GetPoint2(sX, sY, dX, dY, &tX, &tY, &err, i);
							walk(tX, tY);
							if (type >= 20) {
								walk(tX + 1, tY);
								walk(tX - 1, tY);
								walk(tX, tY + 1);
								walk(tX, tY - 1);
							}
						}
						for (std::size_t i = 0; i < walked_count; i++) {
							const auto [x, y] = walked[i];
							game.m_map_list[game.m_client_list[client_h]->m_map_index]->get_owner(&owner, &owner_type, x, y);
							exp += game.m_combat_manager->calculate_attack_effect(owner, owner_type, client_h, hb::shared::owner_class::Player, x, y, type, near_attack, is_dash, true);
						}
						game.m_map_list[game.m_client_list[client_h]->m_map_index]->get_owner(&owner, &owner_type, dX, dY);
						exp += game.m_combat_manager->calculate_attack_effect(owner, owner_type, client_h, hb::shared::owner_class::Player, dX, dY, type, near_attack, is_dash, false);
					}
					else if (game.m_client_list[client_h]->m_item_list[item_index]->m_id_num == 873) { // Firebow
						if (game.m_client_list[client_h]->m_appearance.is_walking) {
							if (game.m_heldenian_initiated != 1) {
								game.m_dynamic_object_manager->add_dynamic_object_list(client_h, hb::shared::owner_class::PlayerIndirect, dynamic_object::Fire3, game.m_client_list[client_h]->m_map_index, dX, dY, (hb::server::random_util::dice(1, 7) + 3) * 1000, 8);
							}
							exp += game.m_combat_manager->calculate_attack_effect(owner, owner_type, client_h, hb::shared::owner_class::Player, dX, dY, type, near_attack, is_dash, false);
						}
					}
					else {
						exp += game.m_combat_manager->calculate_attack_effect(owner, owner_type, client_h, hb::shared::owner_class::Player, dX, dY, type, near_attack, is_dash, false);
					}
				}
				else {
					exp += game.m_combat_manager->calculate_attack_effect(owner, owner_type, client_h, hb::shared::owner_class::Player, dX, dY, type, near_attack, is_dash, false);
				}
			}
			else {
				exp += game.m_combat_manager->calculate_attack_effect(owner, owner_type, client_h, hb::shared::owner_class::Player, dX, dY, type, near_attack, is_dash, false);
			}
			if (game.m_client_list[client_h] == 0) return 0;
			game.m_client_list[client_h]->m_recent_attack_time = time;
		}
	}
	else game.m_mining_manager->check_mining_action(client_h, dX, dY);

	if (exp != 0) {
		hb::server::player_progression::get_exp(game, client_h, exp, true);
	}

	return 1; // the action pipeline sends the MotionConfirm (none for AttackMove's swing)
}

} // namespace hb::server::action
