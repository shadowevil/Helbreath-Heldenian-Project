#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>

class CClient;
class CGame;
class CItem;
class CNpc;

namespace hb::server::war
{
	/// <summary>The points a player starts a Heldenian with: 10000 + 100 per charisma, up to gameplay.max_summon_points (3.82's grant, d-102).</summary>
	/// <tags>heldenian, summon points</tags>
	int heldenian_start_points(const CGame& game, int charisma);
	/// <summary>Whether a Heldenian is being fought on this map: the war runs and the map is one of its maps.</summary>
	/// <tags>heldenian, map</tags>
	bool is_heldenian_battle(const CGame& game, int map_index);
	/// <summary>An NPC's hit dice, which 3.82 pays for its death. Ours keeps the HP range made from it: 2 to 5 times it up to 5 dice, then 5 times + 1 to 6 times.</summary>
	/// <tags>npc, hit dice</tags>
	int npc_hit_dice(const CNpc& npc);
	/// <summary>Gives a kill in a Heldenian to the living player whose living summon made it (3.82).</summary>
	/// <tags>heldenian, contribution, summon</tags>
	void credit_summon_kill(CGame& game, short attacker_h, char attacker_type, int map_index, int contribution);
	/// <summary>Whether the scroll is the player's own, made for the war that runs, and used where 3.82 allows it: on its maps except godh.</summary>
	/// <tags>heldenian, scroll</tags>
	/// <remarks>The war's id is in special effect values 1 (low half) and 2 (high half), as 3.82 stores it.</remarks>
	bool is_current_war_scroll(const CGame& game, int client_h, const CItem& scroll);
	/// <summary>Gives 300 contribution for a war summon scroll of the running Heldenian (3.82).</summary>
	/// <tags>heldenian, contribution, scroll</tags>
	void credit_war_scroll(CGame& game, int client_h, const CItem& scroll);
	/// <summary>Gives 100 contribution per enemy kill held in a flag placed where 3.82 allows one: btfield in a type 1 war, hrampart in a type 2 war.</summary>
	/// <tags>heldenian, contribution, flag</tags>
	void credit_flag(CGame& game, int client_h, int map_index, int flag_kills);
	/// <summary>The contribution a Heldenian pays for: at most 100000 (3.82), and no more than gameplay.max_war_contribution.</summary>
	/// <tags>heldenian, reward</tags>
	int paid_heldenian_contribution(const CGame& game, int contribution);
	/// <summary>Drops contribution that belongs to no crusade, so a Heldenian's is never paid by a crusade.</summary>
	/// <tags>heldenian, crusade, contribution</tags>
	void drop_unowned_contribution(CClient& client);
	/// <summary>Removes a flag's object from the map, when it still stands on that tile, and frees the tile for walking.</summary>
	/// <tags>heldenian, flag, dynamic object</tags>
	void remove_flag_object(CGame& game, int map_index, int object_index, int x, int y);

	/// <summary>Where Gail's teleport sends a player in the running Heldenian; loc is 0 when there is nowhere to go.</summary>
	/// <tags>heldenian, teleport</tags>
	struct heldenian_destination
	{
		int loc = 0;
		std::string_view map_name;
		short x = 0;
		short y = 0;
	};
	/// <summary>The player's Heldenian teleport (3.82): type 1 sends each side to its btfield entry (loc 1, 2), type 2 sends the last winner and the loser to their hrampart entries (loc 3, 4). Civilians and neutrals get none.</summary>
	/// <tags>heldenian, teleport</tags>
	heldenian_destination heldenian_destination_for(const CGame& game, const CClient& client);
	/// <summary>Whether a non-civilian player of side 1 or 2 stands in its own side's command hall (cmdhall_1 or cmdhall_2), where Gail's menu is.</summary>
	/// <tags>heldenian, command hall</tags>
	bool is_in_own_command_hall(const CGame& game, const CClient& client);
}

class WarManager
{
public:
	WarManager() = default;
	~WarManager() = default;
	void set_game(CGame* game) { m_game = game; }

	// ========================================================================
	// Crusade System
	// ========================================================================
	void crusade_war_starter();
	void global_start_crusade_mode();
	void local_start_crusade_mode(uint32_t guild_guid);
	void local_end_crusade_mode(int winner_side);
	void manual_end_crusade_mode(int winner_side);
	void create_crusade_structures();
	void remove_crusade_structures();
	void remove_crusade_npcs(void);
	void remove_crusade_recall_time(void);
	void sync_middleland_map_info();
	void select_crusade_duty_handler(int client_h, int duty);
	void check_crusade_result_calculation(int client_h);
	/// <summary>Loads the crusade, apocalypse and heldenian GUIDs and winners from the Schemata gamedata database (paths.databases.gamedata, db/gamedata.db by default; HH-0147); called once at game start.</summary>
	/// <tags>crusade, apocalypse, heldenian</tags>
	void load_war_state();
	void check_commander_construction_point(int client_h);
	bool set_construction_kit(int map_index, int dX, int dY, int type, int time_cost, int client_h);

	// ========================================================================
	// Grand Magic / Meteor Strike
	// ========================================================================
	void meteor_strike_handler(int map_index);
	void meteor_strike_msg_handler(char attacker_side);
	void calc_meteor_strike_effect_handler(int map_index);
	void do_meteor_strike_damage_handler(int map_index);
	void link_strike_point_map_index();
	void grand_magic_launch_msg_send(int type, char attacker_side);
	void grand_magic_result_handler(char* map_name, int crashed_structure_num, int structure_damage_amount, int casualities, int active_structure, int total_strike_points, char* data);
	void collected_mana_handler(uint16_t aresden_mana, uint16_t elvine_mana);
	void send_collected_mana();

	// ========================================================================
	// Map Status & Guild War Operations
	// ========================================================================
	void send_map_status(int client_h);
	/// <summary>Sends the crusade structure map of map_name (the RequestMapStatus request): the player's own map or middleland.</summary>
	/// <tags>crusade, map status</tags>
	void map_status_handler(int client_h, const char* map_name);
	/// <summary>Summons one crusade war unit for a player (the SummonWarUnit request); type is the unit type and mode the order: 0 follows the summoner, non-zero holds the spot (the client calls it m_selected_faction).</summary>
	/// <tags>crusade, summon, war unit</tags>
	/// <remarks>The unit spawns beside the summoner's server position; the request carries no tile.</remarks>
	void request_summon_war_unit_handler(int client_h, short type, char mode);
	void request_guild_teleport_handler(int client_h);
	void request_set_guild_teleport_loc_handler(int client_h, int dX, int dY, int guild_guid, const char* map_name);
	void request_set_guild_construct_loc_handler(int client_h, int dX, int dY, int guild_guid, const char* map_name);

	// ========================================================================
	// Heldenian Battle System
	// ========================================================================
	void set_heldenian_mode();
	void global_start_heldenian_mode();
	void local_start_heldenian_mode(short v1, short v2, uint32_t heldenian_guid);
	/// <summary>Starts a Heldenian war of type 1 or 2 and returns the type it runs as: 1 when no side has won before (3.82). Returns 0 and changes nothing while a Heldenian, crusade or apocalypse runs.</summary>
	/// <tags>heldenian, gm command</tags>
	int begin_heldenian(int war_type);
	/// <summary>Ends the war with the winner its towers, deaths or flag decide.</summary>
	/// <tags>heldenian</tags>
	void global_end_heldenian_mode();
	/// <summary>Ends the war; winner_side is 1, 2 or 0 for a draw.</summary>
	/// <tags>heldenian</tags>
	void local_end_heldenian_mode(int winner_side);
	bool update_heldenian_status();
	void manual_end_heldenian_mode(int client_h, int winner_side);
	void remove_heldenian_npc(int npc_h);
	void request_heldenian_teleport(int client_h, char* data, size_t msg_size);
	/// <summary>Moves the player to its Heldenian teleport destination (the RequestHeldenianTp request); an index other than the one heldenian_destination_for gives is refused with reason 7.</summary>
	/// <tags>heldenian, teleport</tags>
	void request_heldenian_teleport_now(int client_h, const char* data, size_t msg_size);
	/// <summary>Sells a Heldenian summon scroll (875-880) for construction points (the RequestHeldenianScroll request, d-146): refused when the points are short, charged only once the scroll is in the bag, and bound to the player and the running war.</summary>
	/// <tags>heldenian, summon scroll, construction points</tags>
	void request_heldenian_scroll(int client_h, const char* data, size_t msg_size);
	bool check_heldenian_map(int attacker_h, int map_index, char type);
	void check_heldenian_result_calculation(int client_h);
	void remove_occupy_flags(int map_index);

	// ========================================================================
	// Apocalypse System
	// ========================================================================
	void global_end_apocalypse_mode();
	void local_end_apocalypse();
	void local_start_apocalypse(uint32_t apocalypse_guid);

	// ========================================================================
	// Energy Sphere & Occupy Territory
	// ========================================================================
	void energy_sphere_processor();
	bool check_energy_sphere_destination(int npc_h, short attacker_h, char attacker_type);
	void get_occupy_flag_handler(int client_h);
	size_t compose_flag_status_contents(char* data);
	bool set_occupy_flag(char map_index, int dX, int dY, int side, int ek_num, int client_h);

	// ========================================================================
	// FightZone System
	// ========================================================================
	void fightzone_reserve_handler(int client_h, char* data, size_t msg_size);
	void fightzone_reserve_processor();
	void get_fightzone_ticket_handler(int client_h);

private:
	CGame* m_game = nullptr;
};
