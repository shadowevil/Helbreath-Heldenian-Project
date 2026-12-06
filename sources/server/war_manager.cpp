#include "war_manager.h"
#include "forced_logout.h"
#include "wire_text.h"
#include "db/text_copy.h"
#include "game.h"
#include "notify_sender.h"
#include "owner_type.h"
#include "status_effect_manager.h"
#include "item.h"
#include "combat_manager.h"
#include "entity_manager.h"
#include "dynamic_object_manager.h"
#include "delay_event_manager.h"
#include "item_manager.h"
#include "magic_manager.h"
#include "skill_manager.h"
#include "quest_manager.h"
#include "loot_manager.h"
#include "packet/shared_packets.h"
#include "object_id_range.h"
#include "skill.h"
#include "db/world_loaders.h"
#include "db/war_state.h"
#include "teleport_loc.h"
#include "log.h"
#include "server_log_channels.h"
#include "string_compat.h"
#include "time_utils.h"
#include "action/health.h"
#include "refusal_log.h"
#include "client_draw_extent.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <string_view>
#include <cstdlib>
#include <iterator>
#include "random_util.h"
#include "entity_stream.h"
#include "player_stats.h"
#include "player_progression.h"
#include "teleport_handler.h"

using namespace hb::shared::net;

using hb::log_channel;
using namespace hb::shared::action;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::item;
using namespace hb::shared::direction;
namespace sock = hb::shared::net::socket;
namespace dynamic_object = hb::shared::dynamic_object;
namespace smap = hb::server::map;
namespace sdelay = hb::server::delay_event;
using namespace hb::server::npc;
using namespace hb::server::skill;

extern char G_cData50000[50000];

namespace hb::server::war
{

// War NPC kinds by npc_type. sided: one config row per side (1 Aresden, 2 Elvine);
// otherwise the type has a single row, whatever its side (HH-0257, d-068, d-070).
// summonable: a client may request it through the summon handler; the rest are crusade structures only.
struct war_npc_kind
{
	short npc_type;
	bool sided;
	bool summonable;
};

// 36-39 stay non-summonable until the 2.20 construct-location gate (Game.cpp 48815-48880) has its guild construct location storage (HH-0263).
constexpr war_npc_kind war_npc_kinds[] =
{
	{ 36, true, false },  // Arrow Guard Tower
	{ 37, true, false },  // Cannon Guard Tower
	{ 38, true, false },  // Mana Collector
	{ 39, true, false },  // Detector
	{ 40, true, false },  // Energy Shield Generator
	{ 41, true, false },  // Grand Magic Generator
	{ 42, false, false }, // Mana Stone (neutral)
	{ 43, true, true },  // Light War Beetle
	{ 44, false, true }, // God's Hand Knight
	{ 45, false, true }, // God's Hand Knight (absorb)
	{ 46, false, true }, // Temple Knight
	{ 47, false, true }, // Battle Golem
	{ 51, true, true },  // Catapult
	// 82-89 cost 0 construction points (in 3.82 too), and the summon handler's only gate is that cost, so a client
	// could summon them anywhere at any time; they stay non-summonable until they have a cost (HH-0264).
	{ 82, true, false }, // Sorceress (3.82)
	{ 83, true, false }, // Ancient Temple Knight (3.82)
	{ 84, true, false }, // Elf Master (3.82)
	{ 85, true, false }, // Dark Shadow Knight (3.82)
	{ 86, true, false }, // Heavy Battle Tank (3.82)
	{ 87, true, false }, // Crossbow Turret (3.82)
	{ 88, true, false }, // Barbarian (3.82)
	{ 89, true, false }, // Ancient Giant Cannon (3.82)
};

// Construction kit type 1..4 -> npc_type.
constexpr short kit_npc_types[] = { 36, 37, 38, 39 };

bool is_war_side(int side)
{
	return (side == 1) || (side == 2);
}

bool is_summonable_war_npc(int npc_type)
{
	for (const war_npc_kind& kind : war_npc_kinds)
	{
		if (kind.npc_type == npc_type) return kind.summonable;
	}
	return false;
}

/// <summary>Returns the npc config id of the war NPC of this type for this side, or -1 for an unknown type or a sided type without side 1 or 2.</summary>
/// <tags>npc, summon</tags>
int war_npc_config_id(CGame& game, int npc_type, int side)
{
	for (const war_npc_kind& kind : war_npc_kinds)
	{
		if (kind.npc_type != npc_type) continue;
		if (kind.sided == false) return game.m_entity_manager->find_npc_config_id(kind.npc_type, -1);
		if (is_war_side(side) == false) return -1;
		return game.m_entity_manager->find_npc_config_id(kind.npc_type, static_cast<char>(side));
	}
	return -1;
}

/// <summary>Whether the Heldenian end removes an NPC standing on a Heldenian map: summons, war units, towers and gates.</summary>
/// <tags>heldenian, npc</tags>
/// <remarks>3.82 removes the summoned ones; its towers and gates carry that mark, ours do not, so they go by type.</remarks>
static bool leaves_at_heldenian_end(const CNpc& npc)
{
	constexpr short gate_type = 91;
	return npc.m_is_summoned || (npc.m_type == gate_type)
		|| std::ranges::any_of(war_npc_kinds, [&npc](const war_npc_kind& kind) { return kind.npc_type == npc.m_type; });
}

int heldenian_start_points(const CGame& game, int charisma)
{
	return std::min(10000 + charisma * 100, game.m_max_summon_points);
}

bool is_heldenian_battle(const CGame& game, int map_index)
{
	return game.m_is_heldenian_mode && game.m_heldenian_initiated && (map_index >= 0) && (map_index < MaxMaps)
		&& (game.m_map_list[map_index] != nullptr) && game.m_map_list[map_index]->m_is_heldenian_map;
}

int npc_hit_dice(const CNpc& npc)
{
	constexpr int most_hp_of_five_dice = 25;
	return (npc.m_hp_max <= most_hp_of_five_dice) ? npc.m_hp_max / 5 : npc.m_hp_max / 6;
}

void credit_summon_kill(CGame& game, short attacker_h, char attacker_type, int map_index, int contribution)
{
	if (!is_heldenian_battle(game, map_index)) return;
	if ((attacker_type != hb::shared::owner_class::Npc) || (attacker_h <= 0) || (attacker_h >= MaxNpcs)) return;

	const CNpc* summon = game.m_npc_list[attacker_h];
	if ((summon == nullptr) || summon->m_is_killed || !summon->m_is_summoned) return;
	if (summon->m_follow_owner_type != hb::shared::owner_class::Player) return;

	const int owner_h = summon->m_follow_owner_index;
	if ((owner_h <= 0) || (owner_h >= MaxClients)) return;
	CClient* owner = game.m_client_list[owner_h];
	if ((owner == nullptr) || owner->m_is_killed) return;
	owner->m_war_contribution += contribution;
}

bool is_current_war_scroll(const CGame& game, int client_h, const CItem& scroll)
{
	const CClient& client = *game.m_client_list[client_h];
	if (!is_heldenian_battle(game, client.m_map_index) || (client.m_map_index == game.m_godh_map_index)) return false;
	if (scroll.get_touch_effect_type() != hb::shared::item::TouchEffectType::UniqueOwner) return false;

	const auto& instance = scroll.m_instance;
	if ((instance.touch_effect_value1 != client.m_char_id_num1) || (instance.touch_effect_value2 != client.m_char_id_num2)
		|| (instance.touch_effect_value3 != client.m_char_id_num3)) return false;

	const uint32_t war_id = static_cast<uint16_t>(instance.special_effect_value1)
		| (static_cast<uint32_t>(static_cast<uint16_t>(instance.special_effect_value2)) << 16);
	return (game.m_heldenian_guid != 0) && (war_id == game.m_heldenian_guid);
}

void credit_war_scroll(CGame& game, int client_h, const CItem& scroll)
{
	constexpr int scroll_contribution = 300;
	if (!is_current_war_scroll(game, client_h, scroll)) return;
	CClient& client = *game.m_client_list[client_h];
	client.m_war_contribution = std::min(client.m_war_contribution + scroll_contribution, game.m_max_war_contribution);
}

void credit_flag(CGame& game, int client_h, int map_index, int flag_kills)
{
	constexpr int contribution_per_kill = 100;
	if ((client_h <= 0) || (client_h >= MaxClients) || (game.m_client_list[client_h] == nullptr)) return;
	if (!is_heldenian_battle(game, map_index)) return;

	const std::string_view field = (game.m_heldenian_mode_type == 1) ? "btfield" : "hrampart";
	if (std::string_view(game.m_map_list[map_index]->m_name) != field) return;
	game.m_client_list[client_h]->m_war_contribution += flag_kills * contribution_per_kill;
}

int paid_heldenian_contribution(const CGame& game, int contribution)
{
	constexpr int most_paid = 100 * 1000;
	return std::min({contribution, game.m_max_war_contribution, most_paid});
}

void drop_unowned_contribution(CClient& client)
{
	if ((client.m_crusade_guid == 0) && (client.m_heldenian_guid == 0)) client.m_war_contribution = 0;
}

void remove_flag_object(CGame& game, int map_index, int object_index, int x, int y)
{
	auto& objects = game.m_dynamic_object_manager->m_dynamic_object_list;
	const CDynamicObject* object = objects[object_index];
	if ((object == nullptr) || (object->m_map_index != map_index) || (object->m_x != x) || (object->m_y != y)) return;

	hb::server::entity_stream::send_dynamic_object_event(game, MsgType::Reject, static_cast<char>(map_index),
		object->m_x, object->m_y, object->m_type, static_cast<short>(object_index));
	game.m_map_list[map_index]->set_dynamic_object(0, 0, object->m_x, object->m_y, GameClock::GetTimeMS());
	game.m_map_list[map_index]->set_temp_move_allowed_flag(object->m_x, object->m_y, true);
	delete object;
	objects[object_index] = nullptr;
}

heldenian_destination heldenian_destination_for(const CGame& game, const CClient& client)
{
	if ((game.m_is_heldenian_mode != 1) || client.m_is_player_civil || ((client.m_side != 1) && (client.m_side != 2))) return {};

	if (game.m_heldenian_mode_type == 1)
	{
		if (client.m_side == 1) return {1, "btfield", 68, 225};
		return {2, "btfield", 202, 70};
	}
	if (game.m_heldenian_mode_type == 2)
	{
		if (client.m_side == game.m_last_heldenian_winner) return {3, "hrampart", 81, 42};
		return {4, "hrampart", 156, 153};
	}
	return {};
}

bool is_in_own_command_hall(const CGame& game, const CClient& client)
{
	if (client.m_is_player_civil || (client.m_map_index < 0) || (game.m_map_list[client.m_map_index] == nullptr)) return false;

	// cmdhall_1 is Aresden's (side 1), cmdhall_2 Elvine's (side 2), as map.cpp's side table has it.
	std::string_view hall;
	if (client.m_side == 1) hall = "cmdhall_1";
	else if (client.m_side == 2) hall = "cmdhall_2";
	else return false;
	return hb::server::wire_text(game.m_map_list[client.m_map_index]->m_name) == hall;
}

} // namespace

void WarManager::crusade_war_starter()
{
	hb::time::local_time SysTime{};
	

	if (m_game->m_is_crusade_mode) return;
	if (m_game->m_is_crusade_war_starter == false) return;

	SysTime = hb::time::local_time::now();

	for(int i = 0; i < MaxSchedule; i++)
		if ((m_game->m_crusade_war_schedule[i].day == SysTime.day_of_week) &&
			(m_game->m_crusade_war_schedule[i].hour == SysTime.hour) &&
			(m_game->m_crusade_war_schedule[i].minute == SysTime.minute)) {
			hb::logger::log("Automated crusade initiating");
			global_start_crusade_mode();
			return;
		}
}

void WarManager::global_start_crusade_mode()
{
	uint32_t crusade_guid;
	hb::time::local_time SysTime{};

	// One war event at a time, and a refused start does not use up the day (3.82)
	if (m_game->m_is_heldenian_mode || m_game->m_is_apocalypse_mode) return;

	SysTime = hb::time::local_time::now();
	// At most one crusade per calendar day. 2.20 stored only the weekday, and only on the first start, so each
	// scheduled weekday fired once per process run; the date is recorded on every start (HH-0260, d-069).
	const int today = SysTime.year * 10000 + SysTime.month * 100 + SysTime.day;
	if (m_game->m_latest_crusade_date == today)
		return;
	m_game->m_latest_crusade_date = today;

	crusade_guid = GameClock::GetTimeMS();

	local_start_crusade_mode(crusade_guid);
}

void WarManager::local_start_crusade_mode(uint32_t crusade_guid)
{
	

	if (m_game->m_is_crusade_mode) return;
	m_game->m_is_crusade_mode = true;
	m_game->m_crusade_winner_side = 0;

	if (crusade_guid != 0) {
		hb::server::db::save_war_state(hb::server::db::war_kind::crusade, {crusade_guid, 0});
		m_game->m_crusade_guid = crusade_guid;
	}

	for(int i = 1; i < MaxClients; i++)
		if ((m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_is_init_complete)) {
			m_game->m_client_list[i]->m_crusade_duty = 0;
			m_game->m_client_list[i]->m_construction_point = 0;
			// An owed Heldenian reward is paid, and its contribution cleared, before the crusade takes it over
			check_heldenian_result_calculation(i);
			hb::server::war::drop_unowned_contribution(*m_game->m_client_list[i]);
			m_game->m_client_list[i]->m_crusade_guid = m_game->m_crusade_guid;
			hb::server::notify_sender::send_crusade_state(*m_game, i, m_game->m_is_crusade_mode, m_game->m_client_list[i]->m_crusade_duty);
		}

	for(int i = 0; i < MaxMaps; i++)
		if (m_game->m_map_list[i] != 0) m_game->m_map_list[i]->restore_strike_points();

	create_crusade_structures();

	hb::logger::log("Crusade mode enabled");
}

void WarManager::local_end_crusade_mode(int winner_side)
{
	

	hb::logger::log("local_end_crusade_mode({})", winner_side);

	if (m_game->m_is_crusade_mode == false) return;
	m_game->m_is_crusade_mode = false;

	hb::logger::log("Crusade mode disabled");

	remove_crusade_structures();

	remove_crusade_npcs();

	hb::server::db::save_war_state(hb::server::db::war_kind::crusade, {m_game->m_crusade_guid, winner_side});
	m_game->m_crusade_winner_side = winner_side;
	m_game->m_last_crusade_winner = winner_side;

	for(int i = 1; i < MaxClients; i++)
		if ((m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_is_init_complete)) {
			m_game->m_client_list[i]->m_crusade_duty = 0;
			m_game->m_client_list[i]->m_construction_point = 0;
			hb::server::notify_sender::send_crusade_state(*m_game, i, false, 0);
			hb::server::notify_sender::send_crusade_result(*m_game, i, m_game->m_crusade_winner_side);
		}
	remove_crusade_recall_time();

	if (m_game->m_middleland_map_index != -1) {
	}
}

void WarManager::manual_end_crusade_mode(int winner_side)
{

	if (m_game->m_is_crusade_mode == false) return;

	local_end_crusade_mode(winner_side);
}

void WarManager::create_crusade_structures()
{
	int z, tX, tY, naming_value;
	char name[6], npc_way_point[11];

	std::memset(name, 0, sizeof(name));
	std::memset(npc_way_point, 0, sizeof(npc_way_point));

	for(int i = 0; i < hb::shared::limits::MaxCrusadeStructures; i++)
		if (m_game->m_crusade_structures[i].type != 0) {
			for (z = 0; z < MaxMaps; z++)
				if ((m_game->m_map_list[z] != 0) && (strcmp(m_game->m_map_list[z]->m_name, m_game->m_crusade_structures[i].map_name) == 0)) {
					naming_value = m_game->m_map_list[z]->get_empty_naming_value();
					if (naming_value == -1) {
					}
					else {
						std::snprintf(name, sizeof(name), "XX%d", naming_value);
						name[0] = '_';
						name[1] = z + 65;

						// Sided structures exist on aresden and elvine only; the Mana Stone is neutral and goes anywhere.
						int structure_side = 0;
						if (strcmp(m_game->m_map_list[z]->m_name, "aresden") == 0) structure_side = 1;
						else if (strcmp(m_game->m_map_list[z]->m_name, "elvine") == 0) structure_side = 2;

						int npc_config_id = -1;
						switch (m_game->m_crusade_structures[i].type) {
						case 36:
						case 37:
						case 40:
						case 41:
						case 42:
							npc_config_id = hb::server::war::war_npc_config_id(*m_game, m_game->m_crusade_structures[i].type, structure_side);
							break;
						}

						tX = (int)m_game->m_crusade_structures[i].x;
						tY = (int)m_game->m_crusade_structures[i].y;
						if ((npc_config_id == -1) || (m_game->m_entity_manager->create_new_npc(npc_config_id, name, m_game->m_map_list[z]->m_name, 0, 0, MoveType::Random,
							&tX, &tY, npc_way_point, 0, 0, -1, false) == false))
						{
							m_game->m_map_list[z]->set_naming_value_empty(naming_value);
						}
						else {
							hb::logger::log("Creating Crusade Structure({}) at {}({}, {})", m_game->m_npc_config_list[npc_config_id]->m_npc_name, m_game->m_crusade_structures[i].map_name, tX, tY);
						}
					}
				}
		}
}

void WarManager::remove_crusade_structures()
{
	

	for(int i = 0; i < MaxNpcs; i++)
		if (m_game->m_npc_list[i] != 0) {
			switch (m_game->m_npc_list[i]->m_type) {
			case 36:
			case 37:
			case 38:
			case 39:
			case 40:
			case 41:
			case 42:
				if (m_game->m_entity_manager != NULL)
					m_game->m_entity_manager->delete_entity(i);
				break;
			}
		}
}

void WarManager::remove_crusade_npcs(void)
{
	for(int i = 0; i < MaxNpcs; i++) {
		if (m_game->m_npc_list[i] != 0) {
			if ((m_game->m_npc_list[i]->m_type >= 43 && m_game->m_npc_list[i]->m_type <= 47) || m_game->m_npc_list[i]->m_type == 51) {
				m_game->m_entity_manager->on_entity_killed(i, 0, 0, 0);
			}
		}
	}
}

void WarManager::remove_crusade_recall_time(void)
{
	for(int i = 1; i < MaxClients; i++) {
		if (m_game->m_client_list[i] != 0) {
			if (m_game->m_client_list[i]->m_is_war_location &&
				m_game->m_client_list[i]->m_is_player_civil &&
				m_game->m_client_list[i]->m_is_init_complete) {
				m_game->m_client_list[i]->m_time_left_force_recall = 0;
			}
		}
	}
}

void WarManager::sync_middleland_map_info()
{
	

	if (m_game->m_middleland_map_index != -1) {
		for(int i = 0; i < hb::shared::limits::MaxCrusadeStructures; i++) {
			m_game->m_middle_crusade_structure_info[i].type = 0;
			m_game->m_middle_crusade_structure_info[i].side = 0;
			m_game->m_middle_crusade_structure_info[i].x = 0;
			m_game->m_middle_crusade_structure_info[i].y = 0;
		}
		m_game->m_total_middle_crusade_structures = m_game->m_map_list[m_game->m_middleland_map_index]->m_total_crusade_structures;
		for(int i = 0; i < m_game->m_total_middle_crusade_structures; i++) {
			m_game->m_middle_crusade_structure_info[i].type = m_game->m_map_list[m_game->m_middleland_map_index]->m_crusade_structure_info[i].type;
			m_game->m_middle_crusade_structure_info[i].side = m_game->m_map_list[m_game->m_middleland_map_index]->m_crusade_structure_info[i].side;
			m_game->m_middle_crusade_structure_info[i].x = m_game->m_map_list[m_game->m_middleland_map_index]->m_crusade_structure_info[i].x;
			m_game->m_middle_crusade_structure_info[i].y = m_game->m_map_list[m_game->m_middleland_map_index]->m_crusade_structure_info[i].y;

			/**cp = m_game->m_middle_crusade_structure_info[i].type;
			cp++;
			*cp = m_game->m_middle_crusade_structure_info[i].side;
			cp++;
			sp = (short *)cp;
			*sp = (short)m_game->m_middle_crusade_structure_info[i].x;
			cp += 2;
			sp = (short *)cp;
			*sp = (short)m_game->m_middle_crusade_structure_info[i].y;
			cp += 2;*/
		}

		if (m_game->m_total_middle_crusade_structures != 0) {
		}
	}
}

namespace hb::server::war
{
	// The crusade duties (m_crusade_duty); 0 is none, the value every crusade start, end and login resets to.
	namespace crusade_duty
	{
		constexpr int none = 0;
		constexpr int soldier = 1;
		constexpr int constructor = 2;
		constexpr int commander = 3;
	}

	// The construction points a commander starts with (2.20 v2.19).
	constexpr int commander_construction_points = 3000;
} // namespace hb::server::war

/// <summary>Handles a client's request to take a crusade duty (soldier, constructor or commander); HH-0276.</summary>
/// <tags>crusade, duty, commander</tags>
/// <remarks>Only during a crusade, which is the only time the client offers it (the city hall's crusade-job link and the prompt at login both test crusade mode), and only a duty that exists. The duty may change, as in 2.20; the commander's points come only with a first duty of the crusade (2.20 tested the old duty is 0), so re-selecting the commander does not refill them. No guild-master test until the guild rebuild (d-071).</remarks>
void WarManager::select_crusade_duty_handler(int client_h, int duty)
{
	CClient* client = m_game->m_client_list[client_h];
	if (client == nullptr) return;

	if (duty < hb::server::war::crusade_duty::soldier || duty > hb::server::war::crusade_duty::commander)
	{
		const hb::server::refusal_log_limiter::verdict logged =
			client->m_action_state.refusal_log().note(std::chrono::steady_clock::now());
		if (logged.suppressed > 0)
		{
			hb::logger::warn<log_channel::security>("{} further crusade duty refusal(s) not logged for player={}",
				logged.suppressed, client->m_char_name);
		}
		if (logged.log)
		{
			hb::logger::warn<log_channel::security>("Crusade duty refused: IP={} player={} duty={}",
				client->m_ip_address, client->m_char_name, duty);
		}
		return;
	}
	// Out of a crusade: a client that has not yet heard the crusade end. Nothing to reply.
	if (m_game->m_is_crusade_mode == false) return;
	// Not yet joined to this crusade: the crusade id is set by the crusade start and by request_init_data_handler, so
	// a client that holds back its init data would still carry its stored id. An honest client always has it.
	if (client->m_crusade_guid != m_game->m_crusade_guid) return;

	// The grant keeps its 3.82 terms (the last winner's side, no crusade id yet). With the test above a crusade id of
	// 0 never reaches it in a crusade, so the grant cannot fire today; HH-0263 decides it with the guild rebuild.
	if (m_game->m_last_crusade_winner == client->m_side && client->m_crusade_guid == 0 && duty == hb::server::war::crusade_duty::commander
		&& client->m_crusade_duty == hb::server::war::crusade_duty::none)
	{
		client->m_construction_point = hb::server::war::commander_construction_points;
	}
	client->m_crusade_duty = duty;

	hb::server::notify_sender::send_crusade_state(*m_game, client_h, m_game->m_is_crusade_mode, client->m_crusade_duty);
}

void WarManager::check_crusade_result_calculation(int client_h)
{
	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_var == 1) return;

	if ((m_game->m_is_crusade_mode == false) && (m_game->m_client_list[client_h]->m_crusade_guid != 0)) {
		if (m_game->m_client_list[client_h]->m_war_contribution > m_game->m_max_war_contribution) m_game->m_client_list[client_h]->m_war_contribution = m_game->m_max_war_contribution;
		if (m_game->m_client_list[client_h]->m_crusade_guid == m_game->m_crusade_guid) {
			if (m_game->m_crusade_winner_side == 0) {
				m_game->m_client_list[client_h]->m_exp_stock += (m_game->m_client_list[client_h]->m_war_contribution / 6);
				hb::server::notify_sender::send_crusade_contribution(*m_game, client_h, m_game->m_client_list[client_h]->m_war_contribution);
			}
			else {
				if (m_game->m_crusade_winner_side == m_game->m_client_list[client_h]->m_side) {
					if (m_game->m_client_list[client_h]->m_level <= 80) {
						m_game->m_client_list[client_h]->m_war_contribution += m_game->m_client_list[client_h]->m_level * 100;
					}
					else if (m_game->m_client_list[client_h]->m_level <= 100) {
						m_game->m_client_list[client_h]->m_war_contribution += m_game->m_client_list[client_h]->m_level * 40;
					}
					else m_game->m_client_list[client_h]->m_war_contribution += m_game->m_client_list[client_h]->m_level;
					m_game->m_client_list[client_h]->m_exp_stock += m_game->m_client_list[client_h]->m_war_contribution;
					hb::server::notify_sender::send_crusade_contribution(*m_game, client_h, m_game->m_client_list[client_h]->m_war_contribution);
				}
				else if (m_game->m_crusade_winner_side != m_game->m_client_list[client_h]->m_side) {
					if (m_game->m_client_list[client_h]->m_level <= 80) {
						m_game->m_client_list[client_h]->m_war_contribution += m_game->m_client_list[client_h]->m_level * 100;
					}
					else if (m_game->m_client_list[client_h]->m_level <= 100) {
						m_game->m_client_list[client_h]->m_war_contribution += m_game->m_client_list[client_h]->m_level * 40;
					}
					else m_game->m_client_list[client_h]->m_war_contribution += m_game->m_client_list[client_h]->m_level;
					m_game->m_client_list[client_h]->m_exp_stock += m_game->m_client_list[client_h]->m_war_contribution / 10;
					hb::server::notify_sender::send_crusade_contribution(*m_game, client_h, -1 * m_game->m_client_list[client_h]->m_war_contribution);
				}
			}
		}
		else {
			hb::server::notify_sender::send_crusade_contribution(*m_game, client_h, 0);
		}
		m_game->m_client_list[client_h]->m_crusade_duty = 0;
		m_game->m_client_list[client_h]->m_war_contribution = 0;
		m_game->m_client_list[client_h]->m_crusade_guid = 0;
		m_game->m_client_list[client_h]->m_speed_hack_check_time = GameClock::GetTimeMS();
		m_game->m_client_list[client_h]->m_speed_hack_check_exp = m_game->m_client_list[client_h]->m_exp;
	}
}

void WarManager::load_war_state()
{
	using hb::server::db::war_kind;
	if (const auto crusade = hb::server::db::load_war_state(war_kind::crusade))
	{
		m_game->m_crusade_guid = crusade->guid;
		m_game->m_last_crusade_winner = crusade->winner_side.value_or(0);
		m_game->m_crusade_winner_side = m_game->m_last_crusade_winner; // pays a reward still owed (2.20)
		hb::logger::log("CrusadeGUID = {}, CrusadeWinnerSide = {}", m_game->m_crusade_guid, m_game->m_last_crusade_winner);
	}
	if (const auto apocalypse = hb::server::db::load_war_state(war_kind::apocalypse))
	{
		m_game->m_apocalypse_guid = apocalypse->guid;
		hb::logger::log("ApocalypseGUID = {}", m_game->m_apocalypse_guid);
	}
	if (const auto heldenian = hb::server::db::load_war_state(war_kind::heldenian))
	{
		m_game->m_heldenian_guid = heldenian->guid;
		m_game->m_last_heldenian_winner = static_cast<char>(heldenian->winner_side.value_or(-1));
		hb::logger::log("HeldenianGUID = {}, HeldenianWinnerSide = {}", m_game->m_heldenian_guid, static_cast<int>(m_game->m_last_heldenian_winner));
	}
}

void WarManager::check_commander_construction_point(int client_h)
{
	

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_is_crusade_mode == false) return;
	if (m_game->m_client_list[client_h]->m_construction_point <= 0) return;

	switch (m_game->m_client_list[client_h]->m_crusade_duty) {
	case 1:
	case 2:
	{
		bool is_kept = false;
		for(int i = 0; i < MaxClients; i++)
			if ((m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_crusade_duty == 3) &&
				(m_game->m_client_list[i]->m_side == m_game->m_client_list[client_h]->m_side)) {
				// Another commander of the side takes the points; with none they wait until this one may be given them (HH-0465)
				if (hb::server::forced_logout::is_untouchable(*m_game, *m_game->m_client_list[i])) { is_kept = true; continue; }
				m_game->m_client_list[i]->m_construction_point += m_game->m_client_list[client_h]->m_construction_point;
				m_game->m_client_list[i]->m_war_contribution += (m_game->m_client_list[client_h]->m_construction_point / 10);

				if (m_game->m_client_list[i]->m_construction_point > m_game->m_max_construction_points)
					m_game->m_client_list[i]->m_construction_point = m_game->m_max_construction_points;

				if (m_game->m_client_list[i]->m_war_contribution > m_game->m_max_war_contribution)
					m_game->m_client_list[i]->m_war_contribution = m_game->m_max_war_contribution;

				m_game->send_notify_msg(0, i, Notify::ConstructionPoint, m_game->m_client_list[i]->m_construction_point, m_game->m_client_list[i]->m_war_contribution, 0, 0);
				m_game->m_client_list[client_h]->m_construction_point = 0;
				return;
			}

		if (!is_kept) m_game->m_client_list[client_h]->m_construction_point = 0;
		break;
	}

	case 3:

		break;
	}
}

bool WarManager::set_construction_kit(int map_index, int dX, int dY, int type, int time_cost, int client_h)
{
	int naming_value, tX, tY;
	char name[hb::shared::limits::NpcNameLen], npc_waypoint[11], owner_type;
	short owner_h;

	if ((m_game->m_is_crusade_mode == false) || (m_game->m_client_list[client_h]->m_crusade_duty != 2)) return false;
	// The client places a kit on any tile it draws; a tile further away is a forged request (HH-0449)
	if (!hb::server::in_client_draw_extent(dX - m_game->m_client_list[client_h]->m_x, dY - m_game->m_client_list[client_h]->m_y)) return false;
	if (m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_total_crusade_structures >= hb::shared::limits::MaxCrusadeStructures) {
		m_game->send_notify_msg(0, client_h, Notify::NoMoreCrusadeStructure, 0, 0, 0, 0);
		return false;
	}

	naming_value = m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->get_empty_naming_value();
	if (naming_value == -1) {
	}
	else {

		for(int ix = dX - 3; ix <= dX + 5; ix++)
			for(int iy = dY - 3; iy <= dY + 5; iy++) {
				m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->get_owner(&owner_h, &owner_type, ix, iy);
				if ((owner_h != 0) && (owner_type == hb::shared::owner_class::Npc) && (m_game->m_npc_list[owner_h]->m_action_limit == 5))
				{
					m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_naming_value_empty(naming_value);
					return false;
				}
			}

		if (hb::server::war::is_war_side(m_game->m_client_list[client_h]->m_side) == false)
		{
			m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_naming_value_empty(naming_value);
			return false;
		}
		int npc_config_id = -1;
		if ((type >= 1) && (type <= 4))
			npc_config_id = hb::server::war::war_npc_config_id(*m_game, hb::server::war::kit_npc_types[type - 1], m_game->m_client_list[client_h]->m_side);

		std::memset(name, 0, sizeof(name));
		std::snprintf(name, sizeof(name), "XX%d", naming_value);
		name[0] = '_';
		name[1] = m_game->m_client_list[client_h]->m_map_index + 65;

		std::memset(npc_waypoint, 0, sizeof(npc_waypoint));

		tX = (int)dX;
		tY = (int)dY;
		if ((npc_config_id == -1) || (m_game->m_entity_manager->create_new_npc(npc_config_id, name, m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_name, 0, hb::server::random_util::below(9),
			MoveType::Random, &tX, &tY, npc_waypoint, 0, 0, -1, false, false) == false))
		{
			m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_naming_value_empty(naming_value);
		}
		else {
			hb::logger::log("Structure({}) construction begin({},{})!", m_game->m_npc_config_list[npc_config_id]->m_npc_name, tX, tY);
			return true;
		}
	}

	return false;
}

void WarManager::meteor_strike_handler(int map_index)
{
	int dX, dY, index, target_index, total_esg, effect;
	int target_array[smap::MaxStrikePoints];
	short owner_h;
	char  owner_type;
	uint32_t time = GameClock::GetTimeMS();

	hb::logger::log("Beginning meteor strike procedure");

	if (map_index == -1) {
		hb::logger::error("Meteor strike error: map index is -1");
		return;
	}

	if (m_game->m_map_list[map_index] == 0) {
		hb::logger::error("Meteor strike error: null map");
		return;
	}

	if (m_game->m_map_list[map_index]->m_total_strike_points == 0) {
		hb::logger::error("Meteor strike error: no strike points");
		return;
	}

	for(int i = 0; i < smap::MaxStrikePoints; i++) target_array[i] = -1;

	index = 0;
	for(int i = 0; i < m_game->m_map_list[map_index]->m_total_strike_points; i++) {
		if (m_game->m_map_list[map_index]->m_strike_point[i].hp > 0) {
			target_array[index] = i;
			index++;
		}
	}

	hb::logger::log("Map({}) has {} available strike points", m_game->m_map_list[map_index]->m_name, index);

	m_game->m_meteor_strike_result.casualties = 0;
	m_game->m_meteor_strike_result.crashed_structure_num = 0;
	m_game->m_meteor_strike_result.structure_damage_amount = 0;

	if (index == 0) {
		hb::logger::log("No strike points available");
		m_game->m_delay_event_manager->register_delay_event(sdelay::Type::CalcMeteorStrikeEffect, 0, time + 6000, 0, 0, map_index, 0, 0, 0, 0, 0);
	}
	else {

		for(int i = 1; i < MaxClients; i++)
			if ((m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_is_init_complete) && (m_game->m_client_list[i]->m_map_index == map_index)) {
				m_game->send_notify_msg(0, i, Notify::MeteorStrikeHit, 0, 0, 0, 0);
			}

		for(int i = 0; i < index; i++) {
			target_index = target_array[i];

			if (target_index == -1) {
				hb::logger::error("Strike point error: map index is -1");
				continue;
			}

			dX = m_game->m_map_list[map_index]->m_strike_point[target_index].x;
			dY = m_game->m_map_list[map_index]->m_strike_point[target_index].y;

			total_esg = 0;
			for(int ix = dX - 10; ix <= dX + 10; ix++)
				for(int iy = dY - 10; iy <= dY + 10; iy++) {
					m_game->m_map_list[map_index]->get_owner(&owner_h, &owner_type, ix, iy);
					if ((owner_type == hb::shared::owner_class::Npc) && (m_game->m_npc_list[owner_h] != 0) && (m_game->m_npc_list[owner_h]->m_type == 40)) {
						total_esg++;
					}
				}

			hb::logger::log("Meteor Strike Target({}, {}) ESG({})", dX, dY, total_esg);

			if (total_esg < 2) {

				m_game->m_map_list[map_index]->m_strike_point[target_index].hp -= (2 - total_esg);
				if (m_game->m_map_list[map_index]->m_strike_point[target_index].hp <= 0) {
					m_game->m_map_list[map_index]->m_strike_point[target_index].hp = 0;
					// -1 when the point's related map is not loaded
					const int related_map_index = m_game->m_map_list[map_index]->m_strike_point[target_index].map_index;
					if (related_map_index >= 0) m_game->m_map_list[related_map_index]->m_is_disabled = true;
					m_game->m_meteor_strike_result.crashed_structure_num++;
				}
				else {
					m_game->m_meteor_strike_result.structure_damage_amount += (2 - total_esg);
					effect = hb::server::random_util::dice(1, 5) - 1;
					m_game->m_dynamic_object_manager->add_dynamic_object_list(0, hb::shared::owner_class::PlayerIndirect, dynamic_object::Fire2, map_index,
						static_cast<short>(m_game->m_map_list[map_index]->m_strike_point[target_index].effect_x[effect] + (hb::server::random_util::dice(1, 3) - 2)),
						static_cast<short>(m_game->m_map_list[map_index]->m_strike_point[target_index].effect_y[effect] + (hb::server::random_util::dice(1, 3) - 2)),
						60 * 1000 * 50);
				}
			}
		}

		m_game->m_delay_event_manager->register_delay_event(sdelay::Type::DoMeteorStrikeDamage, 0, time + 1000, 0, 0, map_index, 0, 0, 0, 0, 0);
		m_game->m_delay_event_manager->register_delay_event(sdelay::Type::DoMeteorStrikeDamage, 0, time + 4000, 0, 0, map_index, 0, 0, 0, 0, 0);
		m_game->m_delay_event_manager->register_delay_event(sdelay::Type::CalcMeteorStrikeEffect, 0, time + 6000, 0, 0, map_index, 0, 0, 0, 0, 0);
	}
}

void WarManager::meteor_strike_msg_handler(char attacker_side)
{
	
	uint32_t time = GameClock::GetTimeMS();

	switch (attacker_side) {
	case 1:
		if (m_game->m_elvine_map_index != -1) {
			for(int i = 1; i < MaxClients; i++)
				if ((m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_is_init_complete)) {
					if (strcmp(m_game->m_map_list[m_game->m_client_list[i]->m_map_index]->m_location_name, "elvine") == 0) {
						m_game->send_notify_msg(0, i, Notify::meteor_strike_coming, 1, 0, 0, 0);
					}
					else {
						m_game->send_notify_msg(0, i, Notify::meteor_strike_coming, 2, 0, 0, 0);
					}
				}
			m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MeteorStrike, 0, time + 5000, 0, 0, m_game->m_elvine_map_index, 0, 0, 0, 0, 0);
		}
		else {
			for(int i = 1; i < MaxClients; i++)
				if (m_game->m_client_list[i] != 0) {
					m_game->send_notify_msg(0, i, Notify::meteor_strike_coming, 2, 0, 0, 0);
				}
		}
		break;

	case 2:
		if (m_game->m_aresden_map_index != -1) {
			for(int i = 1; i < MaxClients; i++)
				if ((m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_is_init_complete)) {
					if (strcmp(m_game->m_map_list[m_game->m_client_list[i]->m_map_index]->m_location_name, "aresden") == 0) {
						m_game->send_notify_msg(0, i, Notify::meteor_strike_coming, 3, 0, 0, 0);
					}
					else {
						m_game->send_notify_msg(0, i, Notify::meteor_strike_coming, 4, 0, 0, 0);
					}
				}
			m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MeteorStrike, 0, time + 1000 * 5, 0, 0, m_game->m_aresden_map_index, 0, 0, 0, 0, 0);
		}
		else {
			for(int i = 1; i < MaxClients; i++)
				if (m_game->m_client_list[i] != 0) {
					m_game->send_notify_msg(0, i, Notify::meteor_strike_coming, 4, 0, 0, 0);
				}
		}
		break;
	}
}

void WarManager::calc_meteor_strike_effect_handler(int map_index)
{
	int active_structure, structure_hp[smap::MaxStrikePoints];
	char winner_side, temp_data[120];

	if (m_game->m_is_crusade_mode == false) return;

	for(int i = 0; i < smap::MaxStrikePoints; i++)
		structure_hp[i] = 0;

	active_structure = 0;
	for(int i = 0; i < m_game->m_map_list[map_index]->m_total_strike_points; i++) {
		if (m_game->m_map_list[map_index]->m_strike_point[i].hp > 0) {
			active_structure++;
			structure_hp[i] = m_game->m_map_list[map_index]->m_strike_point[i].hp;
		}
	}

	hb::logger::log("ActiveStructure:{} MapIndex:{} AresdenMap:{} ElvineMap:{}", active_structure, map_index, m_game->m_aresden_map_index, m_game->m_elvine_map_index);

	if (active_structure == 0) {
		if (map_index == m_game->m_aresden_map_index) {
			winner_side = 2;
			local_end_crusade_mode(2);
		}
		else if (map_index == m_game->m_elvine_map_index) {
			winner_side = 1;
			local_end_crusade_mode(1);
		}
		else {
			winner_side = 0;
			local_end_crusade_mode(0);
		}

	}
	else {
		std::memset(temp_data, 0, sizeof(temp_data));
		auto& meteorHdr = *reinterpret_cast<hb::net::MeteorStrikeHeader*>(temp_data);
		meteorHdr.total_points = static_cast<uint16_t>(m_game->m_map_list[map_index]->m_total_strike_points);

		auto* hpEntries = reinterpret_cast<uint16_t*>(temp_data + sizeof(hb::net::MeteorStrikeHeader));
		for (int i = 0; i < m_game->m_map_list[map_index]->m_total_strike_points; i++) {
			hpEntries[i] = static_cast<uint16_t>(structure_hp[i]);
		}

		grand_magic_result_handler(m_game->m_map_list[map_index]->m_name, m_game->m_meteor_strike_result.crashed_structure_num, m_game->m_meteor_strike_result.structure_damage_amount, m_game->m_meteor_strike_result.casualties, active_structure, m_game->m_map_list[map_index]->m_total_strike_points, temp_data);
	}

	m_game->m_meteor_strike_result.casualties = 0;
	m_game->m_meteor_strike_result.crashed_structure_num = 0;
	m_game->m_meteor_strike_result.structure_damage_amount = 0;
}

void WarManager::do_meteor_strike_damage_handler(int map_index)
{
	int damage;

	for(int i = 1; i < MaxClients; i++)
		if ((m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_side != 0) && (m_game->m_client_list[i]->m_map_index == map_index)) {
			if (m_game->m_client_list[i]->m_level < 80)
				damage = m_game->m_client_list[i]->m_level + hb::server::random_util::dice(1, 10);
			else damage = m_game->m_client_list[i]->m_level * 2 + hb::server::random_util::dice(1, 10);
			damage = hb::server::random_util::dice(1, m_game->m_client_list[i]->m_level) + m_game->m_client_list[i]->m_level;
			if (damage > 255) damage = 255;

			if (m_game->m_client_list[i]->m_magic_effect_status[hb::shared::magic::Protect] == 2) { //magic cut in half
				damage = std::max((damage / 2) - 2, 0);
			}

			if (m_game->m_client_list[i]->m_magic_effect_status[hb::shared::magic::Protect] == 5) {
				damage = 0;
			}

			// A strike does not hurt a player in GM mode (2.20 and 3.82 spare admins), nor one who may not be hurt at all
			if (m_game->m_client_list[i]->m_is_gm_mode || hb::server::forced_logout::is_untouchable(*m_game, *m_game->m_client_list[i])) {
				damage = 0;
			}

			hb::server::action::health::apply_delta(*m_game, hb::server::action::health::player(i), -damage, {},
				hb::server::action::hp_cause::meteor);
			if (m_game->m_client_list[i]->m_hp <= 0) {
				m_game->m_combat_manager->client_killed_handler(i, 0, 0, damage);
				m_game->m_meteor_strike_result.casualties++;
			}
			else {
				if (damage > 0) {
					m_game->send_notify_msg(0, i, Notify::Hp, 0, 0, 0, 0);
					hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, i, hb::shared::owner_class::Player, Type::Damage, damage, 0, 0);

					if (m_game->m_client_list[i]->m_skill_using_status[19] != true) {
						m_game->m_map_list[m_game->m_client_list[i]->m_map_index]->clear_owner(0, i, hb::shared::owner_class::Player, m_game->m_client_list[i]->m_x, m_game->m_client_list[i]->m_y);
						m_game->m_map_list[m_game->m_client_list[i]->m_map_index]->set_owner(i, hb::shared::owner_class::Player, m_game->m_client_list[i]->m_x, m_game->m_client_list[i]->m_y);
					}

					if (m_game->m_client_list[i]->m_magic_effect_status[hb::shared::magic::HoldObject] != 0) {
						// 1: Hold-Person 
						// 2: Paralize
						m_game->send_notify_msg(0, i, Notify::MagicEffectOff, hb::shared::magic::HoldObject, m_game->m_client_list[i]->m_magic_effect_status[hb::shared::magic::HoldObject], 0, 0);

						m_game->m_client_list[i]->m_magic_effect_status[hb::shared::magic::HoldObject] = 0;
						m_game->m_delay_event_manager->remove_from_delay_event_list(i, hb::shared::owner_class::Player, hb::shared::magic::HoldObject);
					}
				}
			}
		}
}

void WarManager::link_strike_point_map_index()
{
	int z, x;

	for(int i = 0; i < MaxMaps; i++)
		if ((m_game->m_map_list[i] != 0) && (m_game->m_map_list[i]->m_total_strike_points != 0)) {
			for (z = 0; z < smap::MaxStrikePoints; z++)
				if (strlen(m_game->m_map_list[i]->m_strike_point[z].related_map_name) != 0) {
					for (x = 0; x < MaxMaps; x++)
						if ((m_game->m_map_list[x] != 0) && (strcmp(m_game->m_map_list[x]->m_name, m_game->m_map_list[i]->m_strike_point[z].related_map_name) == 0)) {
							m_game->m_map_list[i]->m_strike_point[z].map_index = x;
							break;
						}
				}
		}
}

void WarManager::grand_magic_launch_msg_send(int type, char attacker_side)
{}

/// <summary>Sends grand_magic_result (PacketNotifyGrandMagicReport) to every player: the strike's map, its damage and the HP of the map's first four strike points.</summary>
/// <tags>crusade, meteor, grand magic, notify</tags>
/// <remarks>data is a MeteorStrikeHeader and then one uint16 HP per strike point.</remarks>
void WarManager::grand_magic_result_handler(char* map_name, int crashed_structure_num, int structure_damage_amount, int casualities, int active_structure, int total_strike_points, char* data)
{
	hb::net::PacketNotifyGrandMagicReport pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::grand_magic_result;
	std::memcpy(pkt.map_name, map_name, strnlen(map_name, sizeof(pkt.map_name) - 1));
	pkt.crashed_structures = static_cast<uint16_t>(crashed_structure_num);
	pkt.structure_damage = static_cast<uint16_t>(structure_damage_amount);
	pkt.casualties = static_cast<uint16_t>(casualities);
	pkt.active_structures = static_cast<uint16_t>(active_structure);
	const int strike_points = std::clamp(total_strike_points, 0, static_cast<int>(std::size(pkt.structure_hp)));
	pkt.strike_point_count = static_cast<uint8_t>(strike_points);
	std::memcpy(pkt.structure_hp, data + sizeof(hb::net::MeteorStrikeHeader), strike_points * sizeof(uint16_t));

	for(int i = 1; i < MaxClients; i++)
		if (m_game->m_client_list[i] != 0) {
			m_game->m_client_list[i]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
		}
}

void WarManager::collected_mana_handler(uint16_t aresden_mana, uint16_t elvine_mana)
{
	if (m_game->m_aresden_map_index != -1) {
		m_game->m_aresden_mana += aresden_mana;
		if (aresden_mana > 0) {
			hb::logger::log("Aresden Mana: {} Total:{}", aresden_mana, m_game->m_aresden_mana);
		}
	}

	if (m_game->m_elvine_map_index != -1) {
		m_game->m_elvine_mana += elvine_mana;
		if (elvine_mana > 0) {
			hb::logger::log("Elvine Mana: {} Total:{}", elvine_mana, m_game->m_elvine_mana);
		}
	}
}

void WarManager::send_collected_mana()
{

	if ((m_game->m_collected_mana[1] == 0) && (m_game->m_collected_mana[2] == 0)) return;

	hb::logger::log("Sending Collected Mana: {} {}", m_game->m_collected_mana[1], m_game->m_collected_mana[2]);

	collected_mana_handler(m_game->m_collected_mana[1], m_game->m_collected_mana[2]);

	m_game->m_collected_mana[0] = 0;
	m_game->m_collected_mana[1] = 0;
	m_game->m_collected_mana[2] = 0;
}

void WarManager::send_map_status(int client_h)
{
	// One page: PacketNotifyCrusadeMapPage, then count entries; is_last marks the final page.
	char data[sizeof(hb::net::PacketNotifyCrusadeMapPage) + 100 * sizeof(hb::net::PacketNotifyMapStatusEntry)];
	std::memset(data, 0, sizeof(data));

	auto& hdr = *reinterpret_cast<hb::net::PacketNotifyCrusadeMapPage*>(data);
	hdr.header.msg_id = MsgId::Notify;
	hdr.header.msg_type = Notify::MapStatusNext;
	hb::server::db::copy_text(hdr.map_name, hb::server::wire_text(m_game->m_client_list[client_h]->m_sending_map_name));
	hdr.first_index = static_cast<int16_t>(m_game->m_client_list[client_h]->m_crusade_info_send_point);

	if (m_game->m_client_list[client_h]->m_crusade_info_send_point == 0)
		m_game->m_client_list[client_h]->m_is_sending_map_status = true;

	auto* entries = reinterpret_cast<hb::net::PacketNotifyMapStatusEntry*>(data + sizeof(hb::net::PacketNotifyCrusadeMapPage));
	int entryCount = 0;

	bool end_of_data = false;
	for (int i = 0; i < 100; i++) {
		if (m_game->m_client_list[client_h]->m_crusade_info_send_point >= hb::shared::limits::MaxCrusadeStructures) { end_of_data = true; break; }
		if (m_game->m_client_list[client_h]->m_crusade_structure_info[m_game->m_client_list[client_h]->m_crusade_info_send_point].type == 0) { end_of_data = true; break; }

		entries[entryCount].type = m_game->m_client_list[client_h]->m_crusade_structure_info[m_game->m_client_list[client_h]->m_crusade_info_send_point].type;
		entries[entryCount].x = m_game->m_client_list[client_h]->m_crusade_structure_info[m_game->m_client_list[client_h]->m_crusade_info_send_point].x;
		entries[entryCount].y = m_game->m_client_list[client_h]->m_crusade_structure_info[m_game->m_client_list[client_h]->m_crusade_info_send_point].y;
		entries[entryCount].side = m_game->m_client_list[client_h]->m_crusade_structure_info[m_game->m_client_list[client_h]->m_crusade_info_send_point].side;

		entryCount++;
		m_game->m_client_list[client_h]->m_crusade_info_send_point++;
	}

	hdr.count = static_cast<uint8_t>(entryCount);
	hdr.is_last = end_of_data ? 1 : 0;

	m_game->m_client_list[client_h]->m_socket->send_msg(data, static_cast<int>(sizeof(hb::net::PacketNotifyCrusadeMapPage) +
		entryCount * sizeof(hb::net::PacketNotifyMapStatusEntry)));
	if (end_of_data) {
		m_game->m_client_list[client_h]->m_is_sending_map_status = false;
	}
}

void WarManager::map_status_handler(int client_h, const char* map_name)
{
	if (m_game->m_client_list[client_h] == 0) return;

	{
		for(int i = 0; i < hb::shared::limits::MaxCrusadeStructures; i++) {
			m_game->m_client_list[client_h]->m_crusade_structure_info[i].type = 0;
			m_game->m_client_list[client_h]->m_crusade_structure_info[i].side = 0;
			m_game->m_client_list[client_h]->m_crusade_structure_info[i].x = 0;
			m_game->m_client_list[client_h]->m_crusade_structure_info[i].y = 0;
		}
		m_game->m_client_list[client_h]->m_crusade_info_send_point = 0;
		std::memset(m_game->m_client_list[client_h]->m_sending_map_name, 0, sizeof(m_game->m_client_list[client_h]->m_sending_map_name));

		if (strcmp(map_name, m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_name) == 0) {
			for(int i = 0; i < m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_total_crusade_structures; i++) {
				if (m_game->m_client_list[client_h]->m_crusade_duty == 3)
				{
					m_game->m_client_list[client_h]->m_crusade_structure_info[i].type = m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_crusade_structure_info[i].type;
					m_game->m_client_list[client_h]->m_crusade_structure_info[i].side = m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_crusade_structure_info[i].side;
					m_game->m_client_list[client_h]->m_crusade_structure_info[i].x = m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_crusade_structure_info[i].x;
					m_game->m_client_list[client_h]->m_crusade_structure_info[i].y = m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_crusade_structure_info[i].y;
				}
				else if (m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_crusade_structure_info[i].type == 42)
				{
					m_game->m_client_list[client_h]->m_crusade_structure_info[i].type = m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_crusade_structure_info[i].type;
					m_game->m_client_list[client_h]->m_crusade_structure_info[i].side = m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_crusade_structure_info[i].side;
					m_game->m_client_list[client_h]->m_crusade_structure_info[i].x = m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_crusade_structure_info[i].x;
					m_game->m_client_list[client_h]->m_crusade_structure_info[i].y = m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_crusade_structure_info[i].y;
				}
			}
			memcpy(m_game->m_client_list[client_h]->m_sending_map_name, m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_name, 10);
		}
		else {
			if (strcmp(map_name, "middleland") == 0) {
				for(int i = 0; i < m_game->m_total_middle_crusade_structures; i++) {
					if (m_game->m_client_list[client_h]->m_crusade_duty == 3)
					{
						m_game->m_client_list[client_h]->m_crusade_structure_info[i].type = m_game->m_middle_crusade_structure_info[i].type;
						m_game->m_client_list[client_h]->m_crusade_structure_info[i].side = m_game->m_middle_crusade_structure_info[i].side;
						m_game->m_client_list[client_h]->m_crusade_structure_info[i].x = m_game->m_middle_crusade_structure_info[i].x;
						m_game->m_client_list[client_h]->m_crusade_structure_info[i].y = m_game->m_middle_crusade_structure_info[i].y;
					}
					else if (m_game->m_middle_crusade_structure_info[i].type == 42)
					{
						m_game->m_client_list[client_h]->m_crusade_structure_info[i].type = m_game->m_middle_crusade_structure_info[i].type;
						m_game->m_client_list[client_h]->m_crusade_structure_info[i].side = m_game->m_middle_crusade_structure_info[i].side;
						m_game->m_client_list[client_h]->m_crusade_structure_info[i].x = m_game->m_middle_crusade_structure_info[i].x;
						m_game->m_client_list[client_h]->m_crusade_structure_info[i].y = m_game->m_middle_crusade_structure_info[i].y;
					}
				}
				strcpy(m_game->m_client_list[client_h]->m_sending_map_name, "middleland");
			}
		}

		send_map_status(client_h);
	}
}

void WarManager::request_summon_war_unit_handler(int client_h, short type, char mode)
{
	constexpr int num = 1;
	char name[6], map_name[11], npc_way_point[11], owner_type;
	int x;
	int naming_value, tX, tY;
	int ret;
	short owner_h;
	uint32_t time = GameClock::GetTimeMS();

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;
	// War units exist only in a crusade. 2.20 relied on construction points alone, but a crafted duty request can grant
	// a commander's points outside one (HH-0264).
	if (m_game->m_is_crusade_mode == false) return;
	// Joined to this crusade (the id request_init_data_handler or the crusade start sets): a client that holds back
	// its init data still carries its stored points and id (HH-0276).
	if (m_game->m_client_list[client_h]->m_crusade_guid != m_game->m_crusade_guid) return;
	if (((strcmp(m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_location_name, "toh3") == 0) || (strcmp(m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_location_name, "icebound") == 0))) {
		return;
	}

	std::memset(npc_way_point, 0, sizeof(npc_way_point));
	std::memset(map_name, 0, sizeof(map_name));

	if (type < 0) return;
	if (type >= MaxNpcTypes) return;

	if (m_game->m_client_list[client_h]->m_construction_point < m_game->m_npc_construction_point[type]) return;
	if ((m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index] != 0) && (m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_is_fixed_day_mode)) return;

	for (x = 1; x <= num; x++) {
		naming_value = m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->get_empty_naming_value();
		if (naming_value == -1) {
		}
		else {
			std::memset(name, 0, sizeof(name));
			std::snprintf(name, sizeof(name), "XX%d", naming_value);
			name[0] = '_';
			name[1] = m_game->m_client_list[client_h]->m_map_index + 65;

			// One lookup by (type, side). A unit whose row is on the other side (GHK, TK, BG) or
			// is neutral still spawns on the summoner's side: change_side overrides the row's side.
			const int summoner_side = m_game->m_client_list[client_h]->m_side;
			const char spawn_side = hb::server::war::is_war_side(summoner_side) ? static_cast<char>(summoner_side) : static_cast<char>(-1);
			int npc_config_id = -1;
			if (hb::server::war::is_summonable_war_npc(type)) npc_config_id = hb::server::war::war_npc_config_id(*m_game, type, summoner_side);
			if (npc_config_id == -1)
			{
				m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_naming_value_empty(naming_value);
				m_game->send_notify_msg(0, client_h, Notify::cannot_construct, 1, 0, 0, 0);
				return;
			}

			hb::logger::log("Request Summon War Unit ({}) ({})", type, m_game->m_npc_config_list[npc_config_id]->m_npc_name);

			// Spawn beside the summoner, where the server has it: the request's x and y are only the position the
			// client claims (2.20 used them; an honest client sends its own tile, so the spawn point is the same).
			// create_new_npc takes the nearest free tile to it (HH-0274).
			tX = m_game->m_client_list[client_h]->m_x;
			tY = m_game->m_client_list[client_h]->m_y;

			ret = false;
			switch (type) {
			case 36:
			case 37:
			case 38:
			case 39:
				// Waits for the guild rebuild (d-071)
				break;
			case 43:
			case 44:
			case 45:
			case 46:
			case 47:
			case 51:
				break;

			case 40:
			case 41:
			case 42:
			case 48:
			case 49:
			case 50:
				break;
			}

			ret = false;
			switch (type) {
			case 36:
			case 37:
				for(int ix = tX - 2; ix <= tX + 2; ix++)
					for(int iy = tY - 2; iy <= tY + 2; iy++) {
						m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->get_owner(&owner_h, &owner_type, ix, iy);
						if ((owner_h != 0) && (owner_type == hb::shared::owner_class::Npc)) {
							switch (m_game->m_npc_list[owner_h]->m_type) {
							case 36:
							case 37:
								ret = true;
								break;
							}
						}
					}

				if ((tY <= 32) || (tY >= 783)) ret = true;
				break;
			}

			if (ret) {
				m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_naming_value_empty(naming_value);
				m_game->send_notify_msg(0, client_h, Notify::cannot_construct, 1, 0, 0, 0);
				return;
			}

			if (mode == 0) {
				ret = m_game->m_entity_manager->create_new_npc(npc_config_id, name, m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_name, 0, 0, MoveType::Follow, &tX, &tY, npc_way_point, 0, 0, spawn_side, false, false, false, false);
				if (m_game->m_entity_manager != 0) m_game->m_entity_manager->set_npc_follow_mode(name, m_game->m_client_list[client_h]->m_char_name, hb::shared::owner_class::Player);
			}
			else ret = m_game->m_entity_manager->create_new_npc(npc_config_id, name, m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_name, 0, 0, MoveType::Guard, &tX, &tY, npc_way_point, 0, 0, spawn_side, false, false, false, false);

			if (ret == false) {
				m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_naming_value_empty(naming_value);
			}
			else {
				m_game->m_client_list[client_h]->m_construction_point -= m_game->m_npc_construction_point[type];
				if (m_game->m_client_list[client_h]->m_construction_point < 0) m_game->m_client_list[client_h]->m_construction_point = 0;
				m_game->send_notify_msg(0, client_h, Notify::ConstructionPoint, m_game->m_client_list[client_h]->m_construction_point, m_game->m_client_list[client_h]->m_war_contribution, 0, 0);
			}
		}
	}
}

void WarManager::request_guild_teleport_handler(int client_h)
{
	// Waits for the guild rebuild (d-071)
}

void WarManager::request_set_guild_teleport_loc_handler(int, int, int, int, const char*)
{
	// Waits for the guild rebuild (d-071)
}

void WarManager::request_set_guild_construct_loc_handler(int, int, int, int, const char*)
{
	// Waits for the guild rebuild (d-071)
}

void WarManager::set_heldenian_mode()
{
	hb::time::local_time SysTime{};

	SysTime = hb::time::local_time::now();
	m_game->m_heldenian_start_hour = SysTime.hour;
	m_game->m_heldenian_start_minute = SysTime.minute;

	if (m_game->m_heldenian_mode_type != 2) {
		m_game->m_heldenian_victory_type = m_game->m_last_heldenian_winner;
	}
}

void WarManager::global_start_heldenian_mode()
{
	uint32_t time = GameClock::GetTimeMS();
	local_start_heldenian_mode(m_game->m_heldenian_mode_type, m_game->m_last_heldenian_winner, time);

}

int WarManager::begin_heldenian(int war_type)
{
	if (m_game->m_is_heldenian_mode || m_game->m_is_crusade_mode || m_game->m_is_apocalypse_mode) return 0;

	const bool has_winner = hb::server::war::is_war_side(m_game->m_last_heldenian_winner);
	m_game->m_heldenian_mode_type = static_cast<char>(((war_type == 2) && has_winner) ? 2 : 1);
	global_start_heldenian_mode();
	return m_game->m_heldenian_mode_type;
}

void WarManager::local_start_heldenian_mode(short v1, short v2, uint32_t heldenian_guid)
{
	int x, naming_value;
	char name[hb::shared::limits::CharNameLen], npc_waypoint_index[10]{}, side, owner_type;
	short owner_h;
	int ret;
	int dX, dY;

	if (m_game->m_is_heldenian_mode) return;

	if ((m_game->m_heldenian_mode_type == -1) || (m_game->m_heldenian_mode_type != v1)) {
		m_game->m_heldenian_mode_type = static_cast<char>(v1);
	}
	if ((m_game->m_last_heldenian_winner != -1) && (m_game->m_last_heldenian_winner == v2)) {
		hb::logger::log<log_channel::events>("Heldenian Mode : {} , Heldenian Last Winner : {}", m_game->m_heldenian_mode_type, m_game->m_last_heldenian_winner);
	}

	// Owed rewards are paid, and their contribution cleared, before this war takes the id and the contribution over
	for (int i = 1; i < MaxClients; i++)
	{
		CClient* client = m_game->m_client_list[i];
		if ((client == nullptr) || !client->m_is_init_complete) continue;
		client->m_var = 0;
		check_crusade_result_calculation(i);
		check_heldenian_result_calculation(i);
	}

	if (heldenian_guid != 0) {
		// 3.82 saves the last winner with the new GUID (LocalStartHeldenianMode), so a restart mid-war keeps it
		hb::server::db::save_war_state(hb::server::db::war_kind::heldenian,
			{heldenian_guid, static_cast<int>(m_game->m_last_heldenian_winner)});
		m_game->m_heldenian_guid = heldenian_guid;
	}
	// The defenders win a type 2 war that no flag decides
	m_game->m_heldenian_victory_type = m_game->m_last_heldenian_winner;
	m_game->m_heldenian_aresden_left_tower = 0;
	m_game->m_heldenian_elvine_left_tower = 0;
	m_game->m_heldenian_aresden_dead = 0;
	m_game->m_heldenian_elvine_dead = 0;

	for(int i = 0; i < MaxClients; i++) {
		if (m_game->m_client_list[i] != 0) {
			if (m_game->m_client_list[i]->m_is_init_complete != true) continue;
			m_game->m_client_list[i]->m_var = 2;
			m_game->m_client_list[i]->m_crusade_duty = 0;
			// Without the GUID the next map change would grant the points a second time
			m_game->m_client_list[i]->m_heldenian_guid = m_game->m_heldenian_guid;
			m_game->m_client_list[i]->m_war_contribution = 0;
			m_game->m_client_list[i]->m_construction_point = hb::server::war::heldenian_start_points(*m_game, m_game->m_client_list[i]->m_charisma);
			m_game->send_notify_msg(0, i, Notify::ConstructionPoint, m_game->m_client_list[i]->m_construction_point, m_game->m_client_list[i]->m_war_contribution, 1, 0);
		}
	}

	for (x = 0; x < MaxMaps; x++) {
		if (m_game->m_map_list[x] == 0) break;
		if (m_game->m_map_list[x]->m_is_heldenian_map) {
			remove_occupy_flags(x);
			for(int i = 0; i < MaxClients; i++) {
				if (m_game->m_client_list[i] == 0) continue;
				if (m_game->m_client_list[i]->m_is_init_complete != true) continue;
				if (m_game->m_client_list[i]->m_map_index != x) continue;
				m_game->send_notify_msg(0, i, Notify::Unknown0BE8, 0, 0, 0, 0);
				hb::server::teleport_handler::request_teleport_handler(*m_game, i, "1   ", 0, -1, -1);
			}
			for(int i = 0; i < MaxNpcs; i++) {
				if (m_game->m_npc_list[i] == 0) continue;
				if (m_game->m_npc_list[i]->m_is_killed) continue;
				if (m_game->m_npc_list[i]->m_map_index != x) continue;
				m_game->m_npc_list[i]->m_is_summoned = true;
				remove_heldenian_npc(i);
			}

			if (m_game->m_heldenian_mode_type == 1) {
				if (strcmp(m_game->m_map_list[x]->m_name, "btfield") == 0) {
					for(int i = 0; i < smap::MaxHeldenianTower; i++) {
						if (m_game->m_map_list[x]->m_heldenian_tower[i].type_id < 1)  break;
						if (m_game->m_map_list[x]->m_heldenian_tower[i].type_id >= MaxNpcTypes) break;
						naming_value = m_game->m_map_list[x]->get_empty_naming_value();
						if (naming_value != -1) {
							dX = m_game->m_map_list[x]->m_heldenian_tower[i].x;
							dY = m_game->m_map_list[x]->m_heldenian_tower[i].y;
							side = m_game->m_map_list[x]->m_heldenian_tower[i].side;
							int npc_config_id = m_game->m_entity_manager->find_npc_config_id(m_game->m_map_list[x]->m_heldenian_tower[i].type_id, side);
							if (npc_config_id == -1)
							{
								m_game->m_map_list[x]->set_naming_value_empty(naming_value);
								continue;
							}
							std::memset(name, 0, sizeof(name));
							std::snprintf(name, sizeof(name), "XX%d", naming_value);
							name[0] = 95;
							name[1] = static_cast<char>(i + 65);
							ret = m_game->m_entity_manager->create_new_npc(npc_config_id, name, m_game->m_map_list[x]->m_name, hb::server::random_util::below(3), 0, MoveType::Random, &dX, &dY, npc_waypoint_index, 0, 0, side, false, false, false, true, false);
							if (ret == 0) {
								m_game->m_map_list[x]->set_naming_value_empty(naming_value);
							}
							else {
								m_game->m_map_list[x]->get_owner(&owner_h, &owner_type, dX, dY);
								if ((owner_h > 0) && (owner_h < MaxNpcs) && (m_game->m_npc_list[owner_h] != 0)) {
									m_game->m_npc_list[owner_h]->m_build_count = 0;
								}
								if (side == 1)	m_game->m_heldenian_aresden_left_tower += 1;
								if (side == 2) m_game->m_heldenian_elvine_left_tower += 1;
							}
						}
					}
					hb::logger::log<log_channel::events>("HeldenianAresdenLeftTower : {} , HeldenianElvineLeftTower : {}", m_game->m_heldenian_aresden_left_tower, m_game->m_heldenian_elvine_left_tower);
					update_heldenian_status();
				}
			}
			else if (m_game->m_heldenian_mode_type == 2) {
				if (strcmp(m_game->m_map_list[x]->m_name, "hrampart") == 0) {
					for(int i = 0; i < smap::MaxHeldenianDoor; i++) {
						// An empty row makes no gate (3.82 stops at the first one)
						if (m_game->m_map_list[x]->m_heldenian_gate_door[i].x < 1) continue;
						naming_value = m_game->m_map_list[x]->get_empty_naming_value();
						if (naming_value != -1) {
							dX = m_game->m_map_list[x]->m_heldenian_gate_door[i].x;
							dY = m_game->m_map_list[x]->m_heldenian_gate_door[i].y;
							// Gate of the winner's side; with no winner (0 or -1) the Elvine gate row spawns neutral.
							const bool has_winner = hb::server::war::is_war_side(m_game->m_last_heldenian_winner);
							side = has_winner ? m_game->m_last_heldenian_winner : static_cast<char>(0);
							int npc_config_id = m_game->m_entity_manager->find_npc_config_id(91, has_winner ? side : static_cast<char>(2));
							if (npc_config_id == -1)
							{
								m_game->m_map_list[x]->set_naming_value_empty(naming_value);
								continue;
							}
							std::memset(name, 0, sizeof(name));
							std::snprintf(name, sizeof(name), "XX%d", naming_value);
							name[0] = 95;
							name[1] = static_cast<char>(i + 65);
							ret = m_game->m_entity_manager->create_new_npc(npc_config_id, name, m_game->m_map_list[x]->m_name, hb::server::random_util::below(3), 0, MoveType::Random, &dX, &dY, npc_waypoint_index, 0, 0, side, false, false, false, true, false);
							if (ret == 0) {
								m_game->m_map_list[x]->set_naming_value_empty(naming_value);
							}
							else {
								m_game->m_map_list[x]->get_owner(&owner_h, &owner_type, dX, dY);
								if ((owner_h > 0) && (owner_h < MaxNpcs) && (m_game->m_npc_list[owner_h] != 0)) {
									m_game->m_npc_list[owner_h]->m_build_count = 0;
									m_game->m_npc_list[owner_h]->m_dir = m_game->m_map_list[x]->m_heldenian_gate_door[i].dir;
								}
							}
						}
					}
				}
			}
		}
	}
	m_game->m_heldenian_initiated = true;
	m_game->m_is_heldenian_mode = true;
	hb::logger::log<log_channel::events>("Heldenian started");
	m_game->m_heldenian_start_time = static_cast<uint32_t>(time(0));

	// No preparation phase (d-121): the fighting starts with the event
	for (int i = 1; i < MaxClients; i++)
	{
		if ((m_game->m_client_list[i] != nullptr) && m_game->m_client_list[i]->m_is_init_complete)
		{
			m_game->send_notify_msg(0, i, Notify::HeldenianStart, 0, 0, 0, 0);
		}
	}
	update_heldenian_status();
}

/// <summary>The side that wins the running war: by towers, then deaths, then the last winner (type 1); by flag, else the defenders (type 2).</summary>
/// <tags>heldenian</tags>
static int heldenian_winner(const CGame& game)
{
	if (game.m_heldenian_mode_type == 1)
	{
		if (game.m_heldenian_aresden_left_tower != game.m_heldenian_elvine_left_tower)
			return (game.m_heldenian_aresden_left_tower > game.m_heldenian_elvine_left_tower) ? 1 : 2;
		if (game.m_heldenian_aresden_dead != game.m_heldenian_elvine_dead)
			return (game.m_heldenian_aresden_dead < game.m_heldenian_elvine_dead) ? 1 : 2;
	}
	return game.m_heldenian_victory_type;
}

void WarManager::global_end_heldenian_mode()
{
	local_end_heldenian_mode(heldenian_winner(*m_game));
}

void WarManager::local_end_heldenian_mode(int winner_side)
{
	if (!m_game->m_is_heldenian_mode) return;
	m_game->m_is_heldenian_mode = false;
	m_game->m_heldenian_initiated = false;

	m_game->m_heldenian_finish_time = static_cast<uint32_t>(time(0));
	m_game->m_last_heldenian_winner = static_cast<char>(hb::server::war::is_war_side(winner_side) ? winner_side : 0);
	hb::logger::log("Heldenian ended, winner side: {}", m_game->m_last_heldenian_winner);

	for (int i = 1; i < MaxClients; i++)
	{
		if ((m_game->m_client_list[i] != nullptr) && m_game->m_client_list[i]->m_is_init_complete)
		{
			m_game->send_notify_msg(0, i, Notify::HeldenianEnd, 0, 0, 0, 0);
			m_game->m_client_list[i]->m_var = 0; // told of the end: check_heldenian_result_calculation may pay him
		}
	}

	for (int map_index = 0; map_index < MaxMaps; map_index++)
	{
		const CMap* map = m_game->m_map_list[map_index];
		if ((map == nullptr) || !map->m_is_heldenian_map) continue;

		for (int npc_h = 1; npc_h < MaxNpcs; npc_h++)
		{
			const CNpc* npc = m_game->m_npc_list[npc_h];
			if ((npc != nullptr) && (npc->m_map_index == map_index) && hb::server::war::leaves_at_heldenian_end(*npc))
			{
				remove_heldenian_npc(npc_h);
			}
		}
		remove_occupy_flags(map_index);
	}
	hb::server::db::save_war_state(hb::server::db::war_kind::heldenian, {m_game->m_heldenian_guid, static_cast<int>(m_game->m_last_heldenian_winner)});
}

bool WarManager::update_heldenian_status()
{
	if (!m_game->m_is_heldenian_mode) return false;

	for (int slot = 0; m_game->m_client_shortcut[slot] != 0; slot++)
	{
		const int client_h = m_game->m_client_shortcut[slot];
		const CClient* client = m_game->m_client_list[client_h];
		if ((client != nullptr) && client->m_is_init_complete && (client->m_map_index == m_game->m_bt_field_map_index))
		{
			m_game->send_notify_msg(0, client_h, Notify::HeldenianCount, m_game->m_heldenian_aresden_left_tower, m_game->m_heldenian_elvine_left_tower, m_game->m_heldenian_aresden_dead, 0, m_game->m_heldenian_elvine_dead, 0);
		}
	}
	return true;
}

void WarManager::manual_end_heldenian_mode(int client_h, int winner_side)
{
	if (!m_game->m_is_heldenian_mode) return;
	if (m_game->m_client_list[client_h] == nullptr) return;
	hb::logger::log<log_channel::events>("GM Order({}): end Heldenian, winner side {}", m_game->m_client_list[client_h]->m_char_name, winner_side);
	local_end_heldenian_mode(winner_side);
}

void WarManager::remove_heldenian_npc(int npc_h)
{
	if (m_game->m_npc_list[npc_h] == 0) return;
	if (m_game->m_npc_list[npc_h]->m_is_killed) return;

	m_game->m_npc_list[npc_h]->m_is_killed = true;
	hb::server::action::health::set(*m_game, hb::server::action::health::npc(npc_h), 0, hb::server::action::hp_cause::death);
	m_game->m_npc_list[npc_h]->m_last_damage = 0;
	m_game->m_npc_list[npc_h]->m_regen_time = 0;
	m_game->m_map_list[m_game->m_npc_list[npc_h]->m_map_index]->m_total_alive_object--;

	m_game->m_entity_manager->release_follow_mode(npc_h, hb::shared::owner_class::Npc);
	m_game->m_npc_list[npc_h]->m_target_index = 0;
	m_game->m_npc_list[npc_h]->m_target_type = 0;

	hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, npc_h, hb::shared::owner_class::Npc, Type::Dying, 0, 1, 0);
	m_game->m_map_list[m_game->m_npc_list[npc_h]->m_map_index]->clear_owner(10, npc_h, hb::shared::owner_class::Npc, m_game->m_npc_list[npc_h]->m_x, m_game->m_npc_list[npc_h]->m_y);
	m_game->m_map_list[m_game->m_npc_list[npc_h]->m_map_index]->set_dead_owner(npc_h, hb::shared::owner_class::Npc, m_game->m_npc_list[npc_h]->m_x, m_game->m_npc_list[npc_h]->m_y);
	m_game->m_npc_list[npc_h]->m_behavior = 4;
	m_game->m_npc_list[npc_h]->m_behavior_turn_count = 0;
	m_game->m_npc_list[npc_h]->m_dead_time = GameClock::GetTimeMS();

}

namespace hb::server::war
{
	// Caps the heldenian-teleport refusal warnings an unauthenticated peer can force on the game port.
	hb::server::refusal_log_limiter heldenian_teleport_refusal_log;
} // namespace

void WarManager::request_heldenian_teleport(int client_h, char* data, size_t msg_size)
{
	char txt[512];

	if (m_game->m_client_list[client_h] == 0) return;

	// The teleport list answers for a loaded character; a connection that never completed init player has none.
	if (!m_game->m_client_list[client_h]->m_is_init_complete)
	{
		const hb::server::refusal_log_limiter::verdict logged = hb::server::war::heldenian_teleport_refusal_log.note(std::chrono::steady_clock::now());
		if (logged.suppressed > 0)
			hb::logger::warn<log_channel::security>("{} further heldenian-teleport refusal(s) not logged", logged.suppressed);
		if (logged.log)
			hb::logger::warn<log_channel::security>("Heldenian teleport refused: no character loaded on client {} from {}",
				client_h, m_game->m_client_list[client_h]->m_ip_address);
		m_game->delete_client(client_h, false, false, false);
		return;
	}

	// Header-only: the request once named the NPC ("Gail"), which only Gail's menu sends.
	if (m_game->packet_or_refuse<hb::net::PacketRequestHeaderOnly>(client_h, data, msg_size) == nullptr) return;
	const hb::server::war::heldenian_destination destination = hb::server::war::heldenian_destination_for(*m_game, *m_game->m_client_list[client_h]);

	// Build response into txt buffer: a teleport list the client reads with the header's msg_id (3.82 never set it)
	std::memset(txt, 0, sizeof(txt));
	auto& header = *reinterpret_cast<hb::net::PacketHeader*>(txt);
	header.msg_id = hb::shared::net::MsgId::ResponseHeldenianTpList;
	header.msg_type = 0;
	auto& resp = *reinterpret_cast<hb::net::HeldenianTeleportResponse*>(txt + sizeof(hb::net::PacketHeader));
	// One list entry follows (3.82 wrote 4, which the client's length check refuses); none when no destination was found.
	resp.count = (destination.loc != 0) ? 1 : 0;
	resp.location = destination.loc;
	hb::server::db::copy_text(resp.map_name, destination.map_name);
	resp.x = destination.x;
	resp.y = destination.y;
	resp.why_return = 0;

	const int ret = m_game->m_client_list[client_h]->m_socket->send_msg(txt, static_cast<int>(sizeof(hb::net::PacketHeader) + sizeof(hb::net::HeldenianTeleportResponse)));
	switch (ret) {
	case sock::Event::QueueFull:
	case sock::Event::SocketError:
	case sock::Event::CriticalError:
	case sock::Event::SocketClosed:
		m_game->delete_client(client_h, true, true);
		break;
	}
}

void WarManager::request_heldenian_teleport_now(int client_h, const char* data, size_t msg_size)
{
	CClient* client = m_game->m_client_list[client_h];
	if ((client == nullptr) || !client->m_is_init_complete || client->m_is_killed || client->m_is_on_waiting_process) return;

	const auto* request = m_game->packet_or_refuse<hb::net::PacketRequestTeleportId>(client_h, data, msg_size);
	if (request == nullptr) return;

	// Only from the player's own command hall, and only to the destination the list offered it (3.82 checked neither).
	constexpr int16_t refused_unavailable = 7;
	const hb::server::war::heldenian_destination destination = hb::server::war::heldenian_destination_for(*m_game, *client);
	const bool forged_index = (destination.loc != 0) && (request->teleport_id != destination.loc);
	if (forged_index)
	{
		const hb::server::refusal_log_limiter::verdict logged = hb::server::war::heldenian_teleport_refusal_log.note(std::chrono::steady_clock::now());
		if (logged.suppressed > 0)
			hb::logger::warn<log_channel::security>("{} further heldenian-teleport refusal(s) not logged", logged.suppressed);
		if (logged.log)
			hb::logger::warn<log_channel::security>("Heldenian teleport refused: {} asked for destination {}, offered {}, from {}",
				client->m_char_name, request->teleport_id, destination.loc, client->m_ip_address);
	}
	const int map_index = (destination.loc != 0) ? hb::server::map::get_map_index(*m_game, destination.map_name) : -1;
	if ((destination.loc == 0) || forged_index || (map_index < 0) || !hb::server::war::is_in_own_command_hall(*m_game, *client))
	{
		hb::net::PacketResponseChargedTeleport reply{};
		reply.header.msg_id = hb::shared::net::MsgId::ResponseChargedTeleport;
		reply.header.msg_type = MsgType::Reject;
		reply.reason = refused_unavailable;
		client->m_socket->send_msg(reinterpret_cast<char*>(&reply), static_cast<int>(sizeof(reply)));
		return;
	}

	// A server-made teleport: it calls the handler directly, as the charged city-hall teleport does.
	hb::server::teleport_handler::request_teleport_handler(*m_game, client_h, "2   ", m_game->m_map_list[map_index]->m_name,
		destination.x, destination.y);
}

void WarManager::request_heldenian_scroll(int client_h, const char* data, size_t msg_size)
{
	CClient* client = m_game->m_client_list[client_h];
	if ((client == nullptr) || !client->m_is_init_complete || client->m_is_killed) return;

	const auto* request = m_game->packet_or_refuse<hb::net::PacketRequestHeldenianScroll>(client_h, data, msg_size);
	if (request == nullptr) return;

	const short item_id = static_cast<short>(request->item_id);
	const int cost = hb::shared::item::heldenian_scroll_cost(item_id);
	if ((m_game->m_is_heldenian_mode != 1) || (m_game->m_heldenian_guid == 0) || (cost == 0)) return;
	// Sold only at Gail's menu: a non-civilian of side 1 or 2 in its own command hall.
	if (!hb::server::war::is_in_own_command_hall(*m_game, *client)) return;
	// Refused while the points are short: 3.82 made the scroll anyway.
	if (client->m_construction_point < cost) return;
	if (m_game->m_item_manager->get_item_space_left(client_h) == 0)
	{
		m_game->m_item_manager->send_item_notify_msg(client_h, Notify::CannotCarryMoreItem, 0, 0);
		return;
	}

	auto* item = new CItem;
	if (!m_game->m_item_manager->init_item_attr(item, item_id))
	{
		delete item;
		return;
	}
	// Bound to the player and to this war: is_current_war_scroll reads these back.
	item->set_touch_effect_type(TouchEffectType::UniqueOwner);
	item->m_instance.touch_effect_value1 = client->m_char_id_num1;
	item->m_instance.touch_effect_value2 = client->m_char_id_num2;
	item->m_instance.touch_effect_value3 = client->m_char_id_num3;
	item->m_instance.special_effect_value1 = static_cast<int16_t>(m_game->m_heldenian_guid & 0xFFFF);
	item->m_instance.special_effect_value2 = static_cast<int16_t>(m_game->m_heldenian_guid >> 16);

	const auto send_failed = [](int ret)
	{
		return (ret == sock::Event::QueueFull) || (ret == sock::Event::SocketError) || (ret == sock::Event::CriticalError) || (ret == sock::Event::SocketClosed);
	};

	int erase_req = 0;
	if (!m_game->m_item_manager->add_client_item_list(client_h, item, &erase_req))
	{
		delete item;
		hb::server::player_stats::calc_total_weight(*m_game, client_h);
		if (send_failed(m_game->m_item_manager->send_item_notify_msg(client_h, Notify::CannotCarryMoreItem, 0, 0)))
			m_game->delete_client(client_h, true, true);
		return;
	}

	// Paid only once the scroll is in the bag.
	client->m_construction_point -= cost;
	if (client->m_cur_weight_load < 0) client->m_cur_weight_load = 0;
	hb::logger::log<log_channel::events>("Heldenian scroll bought: player={} item={} cost={} points_left={}", client->m_char_name, item_id, cost,
		client->m_construction_point);

	const int ret = m_game->m_item_manager->send_item_notify_msg(client_h, Notify::ItemObtained, item, 0);
	if (erase_req == 1) delete item;
	hb::server::player_stats::calc_total_weight(*m_game, client_h);
	if (send_failed(ret))
	{
		m_game->delete_client(client_h, true, true);
		return;
	}

	m_game->send_notify_msg(0, client_h, Notify::ConstructionPoint, client->m_construction_point, client->m_war_contribution, 0, 0);
}

bool WarManager::check_heldenian_map(int attacker_h, int map_index, char type)
{
	short tX, tY;
	int ret;
	class CTile* tile;

	ret = 0;
	if (m_game->m_client_list[attacker_h] == 0) return 0;
	if (m_game->m_is_heldenian_mode) {
		if (type == hb::shared::owner_class::Player) {
			if ((m_game->m_map_list[m_game->m_client_list[attacker_h]->m_map_index] != 0) && (m_game->m_client_list[attacker_h]->m_side > 0)) {
				tX = m_game->m_client_list[attacker_h]->m_x;
				tY = m_game->m_client_list[attacker_h]->m_y;
				if ((tX < 0) || (tX >= m_game->m_map_list[m_game->m_client_list[attacker_h]->m_map_index]->m_size_x) ||
					(tY < 0) || (tY >= m_game->m_map_list[m_game->m_client_list[attacker_h]->m_map_index]->m_size_y)) return 0;
				tile = (class CTile*)(m_game->m_map_list[m_game->m_client_list[attacker_h]->m_map_index]->m_tile + tX + tY * m_game->m_map_list[m_game->m_client_list[attacker_h]->m_map_index]->m_size_x);
				if (tile == 0) return 0;
				if (tile->m_occupy_status != 0) {
					if (tile->m_occupy_status < 0) {
						if (m_game->m_client_list[attacker_h]->m_side == 1) {
							ret = 1;
						}
					}
					else if (tile->m_occupy_status > 0) {
						if (m_game->m_client_list[attacker_h]->m_side == 2) {
							ret = 1;
						}
					}
				}
			}
		}
		else if (type == hb::shared::owner_class::Npc) {
			if ((m_game->m_map_list[m_game->m_npc_list[attacker_h]->m_map_index] != 0) && (map_index != -1) && (m_game->m_npc_list[attacker_h]->m_side > 0)) {
				tX = m_game->m_npc_list[attacker_h]->m_x;
				tY = m_game->m_npc_list[attacker_h]->m_y;
				if ((tX < 0) || (tX >= m_game->m_map_list[m_game->m_npc_list[attacker_h]->m_map_index]->m_size_x) ||
					(tY < 0) || (tY >= m_game->m_map_list[m_game->m_npc_list[attacker_h]->m_map_index]->m_size_y)) return 0;
				tile = (class CTile*)(m_game->m_map_list[m_game->m_npc_list[attacker_h]->m_map_index]->m_tile + tX + tY * m_game->m_map_list[m_game->m_npc_list[attacker_h]->m_map_index]->m_size_x);
				if (tile == 0) return 0;
				if (tile->m_occupy_status != 0) {
					if (tile->m_occupy_status < 0) {
						if (m_game->m_npc_list[attacker_h]->m_side == 1) {
							ret = 1;
						}
					}
					else if (tile->m_occupy_status > 0) {
						if (m_game->m_npc_list[attacker_h]->m_side == 2) {
							ret = 1;
						}
					}
				}
			}
		}
	}
	return ret;
}

void WarManager::check_heldenian_result_calculation(int client_h)
{
	CClient* client = m_game->m_client_list[client_h];
	if (client == nullptr) return;
	// 3.82: once, after the war, and only a player told of its end
	if (client->m_var == 2) return;
	if (m_game->m_is_heldenian_mode || (client->m_heldenian_guid == 0)) return;

	if ((client->m_war_contribution > 0) && (client->m_heldenian_guid == m_game->m_heldenian_guid)
		&& hb::server::war::is_war_side(m_game->m_last_heldenian_winner))
	{
		int reward = hb::server::war::paid_heldenian_contribution(*m_game, client->m_war_contribution);
		reward += (client->m_level < 180) ? (200 - client->m_level) * 100 : 2000;
		if (client->m_side == m_game->m_last_heldenian_winner) reward *= 3;
		client->m_exp_stock += static_cast<uint32_t>(reward);
		hb::logger::log<log_channel::events>("Heldenian reward: player={} exp={}", client->m_char_name, reward);
	}
	client->m_heldenian_guid = 0;
	client->m_war_contribution = 0;
	client->m_construction_point = 0;
	client->m_speed_hack_check_time = GameClock::GetTimeMS();
	client->m_speed_hack_check_exp = client->m_exp;
	m_game->send_notify_msg(0, client_h, Notify::ConstructionPoint, 0, 0, 1, 0);
}

void WarManager::remove_occupy_flags(int map_index)
{
	CMap* map = m_game->m_map_list[map_index];
	if (map == nullptr) return;

	for (int i = 1; i < smap::MaxOccupyFlag; i++)
	{
		const COccupyFlag* flag = map->m_occupy_flag[i];
		if (flag == nullptr) continue;

		hb::server::war::remove_flag_object(*m_game, map_index, flag->m_dynamic_object_index, flag->m_x, flag->m_y);
		delete flag;
		map->m_occupy_flag[i] = nullptr;
	}
	map->m_total_occupy_flags = 0;

	// 3.82 resets every tile's occupation here; it leaves the flag index, which would refuse a new flag on the tile
	for (int i = 0; i < map->m_size_x * map->m_size_y; i++)
	{
		map->m_tile[i].m_occupy_status = 0;
		map->m_tile[i].m_occupy_flag_index = 0;
	}
}

void WarManager::global_end_apocalypse_mode()
{
	if (m_game->m_is_apocalypse_mode == false) return;

	local_end_apocalypse();
}

void WarManager::local_end_apocalypse()
{
	

	m_game->m_is_apocalypse_mode = false;

	for(int i = 1; i < MaxClients; i++) {
		if (m_game->m_client_list[i] != 0) {
			m_game->send_notify_msg(0, i, Notify::ApocGateEndMsg, 0, 0, 0, 0);
		}
	}
	hb::logger::log("Apocalypse mode disabled");
}

void WarManager::local_start_apocalypse(uint32_t apocalypse_guid)
{
	

	m_game->m_is_apocalypse_mode = true;

	if (apocalypse_guid != 0) {
		hb::server::db::save_war_state(hb::server::db::war_kind::apocalypse, {apocalypse_guid, std::nullopt});
	}

	for(int i = 1; i < MaxClients; i++) {
		if (m_game->m_client_list[i] != 0) {
			m_game->send_notify_msg(0, i, Notify::ApocGateStartMsg, 0, 0, 0, 0);
		}
	}
	hb::logger::log("Apocalypse mode enabled");
}

void WarManager::energy_sphere_processor()
{
	int naming_value, c_index, temp, pX, pY;
	char sa, cName_Internal[31], waypoint[31];

	if (m_game->m_middleland_map_index < 0) return;
	if (m_game->m_map_list[m_game->m_middleland_map_index] == 0) return;
	if (hb::server::random_util::dice(1, 2000) != 123) return;
	if (m_game->m_total_game_server_clients < 500) return;

	if (m_game->m_map_list[m_game->m_middleland_map_index]->m_cur_energy_sphere_goal_point_index >= 0) return;

	c_index = hb::server::random_util::dice(1, m_game->m_map_list[m_game->m_middleland_map_index]->m_total_energy_sphere_creation_point);

	if (m_game->m_map_list[m_game->m_middleland_map_index]->m_energy_sphere_creation_list[c_index].type == 0) return;

	sa = 0;
	pX = m_game->m_map_list[m_game->m_middleland_map_index]->m_energy_sphere_creation_list[c_index].x;
	pY = m_game->m_map_list[m_game->m_middleland_map_index]->m_energy_sphere_creation_list[c_index].y;
	std::memset(waypoint, 0, sizeof(waypoint));

	naming_value = m_game->m_map_list[m_game->m_middleland_map_index]->get_empty_naming_value();
	if (naming_value != -1) {
		std::memset(cName_Internal, 0, sizeof(cName_Internal));
		std::snprintf(cName_Internal, sizeof(cName_Internal), "XX%d", naming_value);
		cName_Internal[0] = '_';
		cName_Internal[1] = m_game->m_middleland_map_index + 65;

		int npc_config_id = m_game->m_entity_manager->find_npc_config_id(hb::shared::owner::EnergySphere, -1);
		if (npc_config_id == -1)
		{
			m_game->m_map_list[m_game->m_middleland_map_index]->set_naming_value_empty(naming_value);
			return;
		}
		if ((m_game->m_entity_manager->create_new_npc(npc_config_id, cName_Internal, m_game->m_map_list[m_game->m_middleland_map_index]->m_name, hb::server::random_util::below(5), sa, MoveType::Random, &pX, &pY, waypoint, 0, 0, -1, false, false, false)) == false) {
			m_game->m_map_list[m_game->m_middleland_map_index]->set_naming_value_empty(naming_value);
			return;
		}
	}

	temp = hb::server::random_util::dice(1, m_game->m_map_list[m_game->m_middleland_map_index]->m_total_energy_sphere_goal_point);
	if (m_game->m_map_list[m_game->m_middleland_map_index]->m_energy_sphere_goal_list[temp].result == 0) return;

	m_game->m_map_list[m_game->m_middleland_map_index]->m_cur_energy_sphere_goal_point_index = temp;

	for(int i = 1; i < MaxClients; i++)
		if ((m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_is_init_complete)) {
			m_game->send_notify_msg(0, i, Notify::EnergySphereCreated, pX, pY, 0, 0);
		}

	hb::logger::log<log_channel::events>("Energy sphere created at ({}, {})", pX, pY);
}

bool WarManager::check_energy_sphere_destination(int npc_h, short attacker_h, char attacker_type)
{
	int sX, sY, dX, dY, goal_map_index;
	char result;

	if (m_game->m_npc_list[npc_h] == 0) return false;
	if (m_game->m_map_list[m_game->m_npc_list[npc_h]->m_map_index]->m_cur_energy_sphere_goal_point_index == -1) return false;

	if (m_game->m_npc_list[npc_h]->m_map_index != m_game->m_middleland_map_index) {
		goal_map_index = m_game->m_npc_list[npc_h]->m_map_index;

		sX = m_game->m_npc_list[npc_h]->m_x;
		sY = m_game->m_npc_list[npc_h]->m_y;

		result = m_game->m_map_list[goal_map_index]->m_energy_sphere_goal_list[m_game->m_map_list[goal_map_index]->m_cur_energy_sphere_goal_point_index].result;
		dX = m_game->m_map_list[goal_map_index]->m_energy_sphere_goal_list[m_game->m_map_list[goal_map_index]->m_cur_energy_sphere_goal_point_index].aresden_x;
		dY = m_game->m_map_list[goal_map_index]->m_energy_sphere_goal_list[m_game->m_map_list[goal_map_index]->m_cur_energy_sphere_goal_point_index].aresden_y;
		if ((sX >= dX - 2) && (sX <= dX + 2) && (sY >= dY - 2) && (sY <= dY + 2)) {
			m_game->m_map_list[goal_map_index]->m_cur_energy_sphere_goal_point_index = -1;

			if ((attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[attacker_h] != 0)) {
				if (m_game->m_client_list[attacker_h]->m_side == 1) { // Aresden (Side:1)
					m_game->m_client_list[attacker_h]->m_contribution += 5;
					hb::logger::log<log_channel::events>("EnergySphere Hit By Aresden Player ({})", m_game->m_client_list[attacker_h]->m_char_name);
				}
				else {
					m_game->m_client_list[attacker_h]->m_contribution -= 10;
				}

				for(int i = 1; i < MaxClients; i++)
					if ((m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_is_init_complete)) {
						m_game->send_notify_msg(0, i, Notify::EnergySphereGoalIn, result, m_game->m_client_list[attacker_h]->m_side, 2, m_game->m_client_list[attacker_h]->m_char_name,
							m_game->m_client_list[attacker_h]->m_contribution);
					}
			}
			return true;
		}

		dX = m_game->m_map_list[goal_map_index]->m_energy_sphere_goal_list[m_game->m_map_list[goal_map_index]->m_cur_energy_sphere_goal_point_index].elvine_x;
		dY = m_game->m_map_list[goal_map_index]->m_energy_sphere_goal_list[m_game->m_map_list[goal_map_index]->m_cur_energy_sphere_goal_point_index].elvine_y;
		if ((sX >= dX - 2) && (sX <= dX + 2) && (sY >= dY - 2) && (sY <= dY + 2)) {
			m_game->m_map_list[goal_map_index]->m_cur_energy_sphere_goal_point_index = -1;

			if ((attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[attacker_h] != 0)) {
				if (m_game->m_client_list[attacker_h]->m_side == 2) { // Elvine (Side:2)
					m_game->m_client_list[attacker_h]->m_contribution += 5;
					hb::logger::log<log_channel::events>("EnergySphere Hit By Elvine Player ({})", m_game->m_client_list[attacker_h]->m_char_name);
				}
				else {
					m_game->m_client_list[attacker_h]->m_contribution -= 10;
				}

				for(int i = 1; i < MaxClients; i++)
					if ((m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_is_init_complete)) {
						m_game->send_notify_msg(0, i, Notify::EnergySphereGoalIn, result, m_game->m_client_list[attacker_h]->m_side, 1, m_game->m_client_list[attacker_h]->m_char_name,
							m_game->m_client_list[attacker_h]->m_contribution);
					}
			}
		}
		return false;
	}
	else {

		sX = m_game->m_npc_list[npc_h]->m_x;
		sY = m_game->m_npc_list[npc_h]->m_y;

		result = m_game->m_map_list[m_game->m_middleland_map_index]->m_energy_sphere_goal_list[m_game->m_map_list[m_game->m_middleland_map_index]->m_cur_energy_sphere_goal_point_index].result;
		dX = m_game->m_map_list[m_game->m_middleland_map_index]->m_energy_sphere_goal_list[m_game->m_map_list[m_game->m_middleland_map_index]->m_cur_energy_sphere_goal_point_index].aresden_x;
		dY = m_game->m_map_list[m_game->m_middleland_map_index]->m_energy_sphere_goal_list[m_game->m_map_list[m_game->m_middleland_map_index]->m_cur_energy_sphere_goal_point_index].aresden_y;
		if ((sX >= dX - 4) && (sX <= dX + 4) && (sY >= dY - 4) && (sY <= dY + 4)) {
			m_game->m_map_list[m_game->m_middleland_map_index]->m_cur_energy_sphere_goal_point_index = -1;

			if ((attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[attacker_h] != 0)) {
				if (m_game->m_client_list[attacker_h]->m_side == 1) { // Aresden (Side:1)
					m_game->m_client_list[attacker_h]->m_contribution += 5;
					hb::logger::log<log_channel::events>("EnergySphere Hit By Aresden Player ({})", m_game->m_client_list[attacker_h]->m_char_name);
				}
				else {
					m_game->m_client_list[attacker_h]->m_contribution -= 10;
				}

				for(int i = 1; i < MaxClients; i++)
					if ((m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_is_init_complete)) {
						m_game->send_notify_msg(0, i, Notify::EnergySphereGoalIn, result, m_game->m_client_list[attacker_h]->m_side, 2, m_game->m_client_list[attacker_h]->m_char_name,
							m_game->m_client_list[attacker_h]->m_contribution);
					}
			}
			return true;
		}

		dX = m_game->m_map_list[m_game->m_middleland_map_index]->m_energy_sphere_goal_list[m_game->m_map_list[m_game->m_middleland_map_index]->m_cur_energy_sphere_goal_point_index].elvine_x;
		dY = m_game->m_map_list[m_game->m_middleland_map_index]->m_energy_sphere_goal_list[m_game->m_map_list[m_game->m_middleland_map_index]->m_cur_energy_sphere_goal_point_index].elvine_y;
		if ((sX >= dX - 4) && (sX <= dX + 4) && (sY >= dY - 4) && (sY <= dY + 4)) {
			m_game->m_map_list[m_game->m_middleland_map_index]->m_cur_energy_sphere_goal_point_index = -1;

			if ((attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[attacker_h] != 0)) {
				if (m_game->m_client_list[attacker_h]->m_side == 2) { // Elvine (Side:2)
					m_game->m_client_list[attacker_h]->m_contribution += 5;
					hb::logger::log<log_channel::events>("EnergySphere Hit By Aresden Player ({})", m_game->m_client_list[attacker_h]->m_char_name);
				}
				else {
					m_game->m_client_list[attacker_h]->m_contribution -= 10;
				}

				for(int i = 1; i < MaxClients; i++)
					if ((m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_is_init_complete)) {
						m_game->send_notify_msg(0, i, Notify::EnergySphereGoalIn, result, m_game->m_client_list[attacker_h]->m_side, 1, m_game->m_client_list[attacker_h]->m_char_name,
							m_game->m_client_list[attacker_h]->m_contribution);
					}
			}
			return true;
		}
		return false;
	}
}

void WarManager::get_occupy_flag_handler(int client_h)
{
	int   num, ret, erase_req, ek_num;
	CItem* item;
	// A flag holds at most 12 enemy kills (2.20, d-146).
	constexpr int most_flag_kills = 12;

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_enemy_kill_count < 3) return;

	short flag_id = 0;
	switch (m_game->m_client_list[client_h]->m_side) {
	case 1: flag_id = ItemId::AresdenFlag; break;
	case 2: flag_id = ItemId::ElvineFlag; break;
	default: return;
	}

	num = 1;
	for(int i = 1; i <= num; i++) {

		item = new CItem;
		if (m_game->m_item_manager->init_item_attr(item, flag_id) == false) {
			delete item;
		}
		else {

			if (m_game->m_item_manager->add_client_item_list(client_h, item, &erase_req)) {
				if (m_game->m_client_list[client_h]->m_cur_weight_load < 0) m_game->m_client_list[client_h]->m_cur_weight_load = 0;

				if (m_game->m_client_list[client_h]->m_enemy_kill_count > most_flag_kills) {
					ek_num = most_flag_kills;
					m_game->m_client_list[client_h]->m_enemy_kill_count -= most_flag_kills;
				}
				else {
					ek_num = m_game->m_client_list[client_h]->m_enemy_kill_count;
					m_game->m_client_list[client_h]->m_enemy_kill_count = 0;
				}

				item->m_instance.special_effect_value1 = ek_num;

				hb::logger::log<log_channel::events>("Flag captured: player={} flag_ek={} player_ek={}", m_game->m_client_list[client_h]->m_char_name, ek_num, m_game->m_client_list[client_h]->m_enemy_kill_count);

				ret = m_game->m_item_manager->send_item_notify_msg(client_h, Notify::ItemObtained, item, 0);
				if (erase_req == 1) delete item;

				hb::server::player_stats::calc_total_weight(*m_game, client_h);

				switch (ret) {
				case sock::Event::QueueFull:
				case sock::Event::SocketError:
				case sock::Event::CriticalError:
				case sock::Event::SocketClosed:
					m_game->delete_client(client_h, true, true);
					return;
				}

				m_game->send_notify_msg(0, client_h, Notify::EnemyKills, m_game->m_client_list[client_h]->m_enemy_kill_count, 0, 0, 0);
			}
			else
			{
				delete item;

				hb::server::player_stats::calc_total_weight(*m_game, client_h);

				ret = m_game->m_item_manager->send_item_notify_msg(client_h, Notify::CannotCarryMoreItem, 0, 0);

				switch (ret) {
				case sock::Event::QueueFull:
				case sock::Event::SocketError:
				case sock::Event::CriticalError:
				case sock::Event::SocketClosed:
					m_game->delete_client(client_h, true, true);
					return;
				}
			}
		}
	}
}

size_t WarManager::compose_flag_status_contents(char* data)
{
	hb::time::local_time SysTime{};
	char txt[120];
	

	if (m_game->m_middleland_map_index < 0) return 0;

	SysTime = hb::time::local_time::now();
	strcat(data, "[FILE-DATE]\n\n");

	std::snprintf(txt, sizeof(txt), "file-saved-date: %d %d %d %d %d\n", SysTime.year, SysTime.month, SysTime.day, SysTime.hour, SysTime.minute);
	strcat(data, txt);
	strcat(data, "\n\n");

	for(int i = 1; i < smap::MaxOccupyFlag; i++)
		if (m_game->m_map_list[m_game->m_middleland_map_index]->m_occupy_flag[i] != 0) {

			std::snprintf(txt, sizeof(txt), "flag = %d %d %d %d", m_game->m_map_list[m_game->m_middleland_map_index]->m_occupy_flag[i]->m_side,
				m_game->m_map_list[m_game->m_middleland_map_index]->m_occupy_flag[i]->m_x,
				m_game->m_map_list[m_game->m_middleland_map_index]->m_occupy_flag[i]->m_y,
				m_game->m_map_list[m_game->m_middleland_map_index]->m_occupy_flag[i]->m_enemy_kill_count);
			strcat(data, txt);
			strcat(data, "\n");
		}

	strcat(data, "\n\n");

	return strlen(data);
}

bool WarManager::set_occupy_flag(char map_index, int dX, int dY, int side, int ek_num, int client_h)
{
	int   dynamic_object_index, index;
	class CTile* tile;
	uint32_t time;

	time = GameClock::GetTimeMS();

	if (m_game->m_map_list[map_index] == 0) return false;
	// A flag stands on a Heldenian map (3.82 names them one by one), on a tile the player's client draws (HH-0449)
	if (!m_game->m_map_list[map_index]->m_is_heldenian_map) return false;
	if ((client_h > 0) && (m_game->m_client_list[client_h] != 0)
		&& !hb::server::in_client_draw_extent(dX - m_game->m_client_list[client_h]->m_x, dY - m_game->m_client_list[client_h]->m_y)) return false;
	if (!m_game->m_is_heldenian_mode || !m_game->m_heldenian_initiated) return false;
	if ((m_game->m_heldenian_mode_type == 1) && (m_game->m_bt_field_map_index == -1)) return false;
	if ((m_game->m_heldenian_mode_type == 2) && (m_game->m_godh_map_index == -1)) return false;

	// The edge test first: dX, dY come from the client, and the tile read below must stay on the map (HH-0273).
	if ((dX < 25) || (dX >= m_game->m_map_list[map_index]->m_size_x - 25) ||
		(dY < 25) || (dY >= m_game->m_map_list[map_index]->m_size_y - 25)) return false;
	tile = (class CTile*)(m_game->m_map_list[map_index]->m_tile + dX + dY * m_game->m_map_list[map_index]->m_size_x);
	if (tile->m_attribute != 0) return false;
	side = m_game->m_last_heldenian_winner;

	if ((client_h > 0) && (m_game->m_client_list[client_h] != 0)) {
		if (m_game->m_client_list[client_h]->m_side != side) return false;
	}

	tile = (class CTile*)(m_game->m_map_list[map_index]->m_tile + dX + dY * m_game->m_map_list[map_index]->m_size_x);
	if (tile->m_occupy_flag_index != 0) return false;
	if (tile->m_is_move_allowed == false)  return false;

	for(int ix = dX - 3; ix <= dX + 3; ix++)
		for(int iy = dY - 3; iy <= dY + 3; iy++) {
			if ((ix == dX) && (iy == dY)) {

			}
			else {
				tile = (class CTile*)(m_game->m_map_list[map_index]->m_tile + ix + iy * m_game->m_map_list[map_index]->m_size_x);
				if ((tile->m_occupy_flag_index != 0) && (tile->m_occupy_flag_index > 0) &&
					(tile->m_occupy_flag_index < smap::MaxOccupyFlag) && (m_game->m_map_list[map_index]->m_occupy_flag[tile->m_occupy_flag_index] != 0)) {
					if (m_game->m_map_list[map_index]->m_occupy_flag[tile->m_occupy_flag_index]->m_side == side) return false;
				}
			}
		}

	if (m_game->m_map_list[map_index]->m_total_occupy_flags >= smap::MaxOccupyFlag) {
		return false;
	}

	switch (side) {
	case 1:	dynamic_object_index = m_game->m_dynamic_object_manager->add_dynamic_object_list(0, 0, dynamic_object::AresdenFlag1, map_index, dX, dY, 0, 0);	break;
	case 2:	dynamic_object_index = m_game->m_dynamic_object_manager->add_dynamic_object_list(0, 0, dynamic_object::ElvineFlag1, map_index, dX, dY, 0, 0);	break;
	default: dynamic_object_index = 0;
	}
	if (dynamic_object_index == 0) return false; // no object, no flag (3.82)

	const int flag_kills = ek_num;
	ek_num = 1;
	index = m_game->m_map_list[map_index]->register_occupy_flag(dX, dY, side, ek_num, dynamic_object_index);
	if (index < 0) {
		hb::server::war::remove_flag_object(*m_game, map_index, dynamic_object_index, dX, dY);
		return false;
	}

	tile = (class CTile*)(m_game->m_map_list[map_index]->m_tile + dX + dY * m_game->m_map_list[map_index]->m_size_x);
	tile->m_occupy_flag_index = index;

	m_game->m_map_list[map_index]->m_total_occupy_flags++;

	if (m_game->m_heldenian_mode_type == 1) {
		for(int ix = dX - 3; ix <= dX + 3; ix++)
			for(int iy = dY - 3; iy <= dY + 3; iy++) {
				if ((ix < 0) || (ix >= m_game->m_map_list[map_index]->m_size_x) ||
					(iy < 0) || (iy >= m_game->m_map_list[map_index]->m_size_y)) {
				}
				else {
					tile = (class CTile*)(m_game->m_map_list[map_index]->m_tile + ix + iy * m_game->m_map_list[map_index]->m_size_x);
					switch (side) {
					case 1:
						tile->m_occupy_status -= ek_num;
						break;
					case 2:
						tile->m_occupy_status += ek_num;
						break;
					}
				}
			}
	}

	if (m_game->m_heldenian_mode_type == 2) {
		if (side == m_game->m_last_heldenian_winner) {
			m_game->m_heldenian_victory_type = side;
		}
	}
	hb::server::war::credit_flag(*m_game, client_h, map_index, flag_kills);
	return true;
}

void WarManager::fightzone_reserve_handler(int client_h, char* data, size_t msg_size)
{
}

void WarManager::fightzone_reserve_processor()
{
}

void WarManager::get_fightzone_ticket_handler(int client_h)
{
}
