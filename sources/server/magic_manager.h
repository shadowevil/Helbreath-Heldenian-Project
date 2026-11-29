#pragma once

#include <cstdint>
#include "direction_helpers.h"
#include "net/net_constants.h"
using hb::shared::direction::direction;

class CGame;

// Magic casting range limits (server-enforced)
// Cast range is 1 tile inside the viewport so players can only target what's fully visible
constexpr int MaxCastRangeX   = hb::shared::view::RangeX;  // 11 tiles
constexpr int MaxCastRangeY   = hb::shared::view::RangeY;  // 7 tiles
// Auto-aim snaps to a target's current position to compensate for network latency
// Keep tight — this is lag compensation, not a targeting crutch
constexpr int MaxAutoAimRange = 2;

class MagicManager
{
public:
	MagicManager() = default;
	~MagicManager() = default;

	void set_game(CGame* game) { m_game = game; }

	// Magic config
	bool send_client_magic_configs(int client_h);
	void reload_magic_configs();

	// Magic casting
	/// <summary>Handles one cast of a spell or magic item: admission, aim, mana, fail rolls and the spell's effect.</summary>
	/// <tags>magic, spell, cast, mana</tags>
	void player_magic_handler(int client_h, int dX, int dY, short type, bool item_effect = false, int v1 = 0, uint16_t targetObjectID = 0);
	int client_motion_magic_handler(int client_h, short sX, short sY, direction dir);

	// Magic study
	void request_study_magic_handler(int client_h, const char* name, bool is_purchase = true);
	int get_magic_number(char* magic_name, int* req_int, int* cost);
	void get_magic_ability_handler(int client_h);

	// Magic checks
	int get_weather_magic_bonus_effect(short type, char wheather_status);

private:
	// player_magic_handler's stages (HH-0135), in the order it runs them: admit -> aim -> gate -> cast chance ->
	// mana cost -> fail rolls -> power -> reveal caster -> civil rules -> the spell's effect (one per magic type, or
	// the delayed branch) -> finish. A bool stage returns false where the 3.82 function returned.
	struct player_cast_context;
	void player_magic_finish(player_cast_context& c);
	bool player_magic_admit(player_cast_context& c);
	bool player_magic_aim(player_cast_context& c);
	bool player_magic_gate(player_cast_context& c);
	void player_magic_cast_chance(player_cast_context& c);
	void player_magic_mana_cost(player_cast_context& c);
	bool player_magic_fail_rolls(player_cast_context& c);
	bool player_magic_power(player_cast_context& c);
	void player_magic_reveal_caster(player_cast_context& c);
	bool player_magic_civil_rules(player_cast_context& c);
	void player_magic_damage_spot(player_cast_context& c);
	void player_magic_hp_up_spot(player_cast_context& c);
	void player_magic_damage_area(player_cast_context& c);
	void player_magic_sp_down_area(player_cast_context& c);
	bool player_magic_polymorph(player_cast_context& c);
	void player_magic_cancellation(player_cast_context& c);
	void player_magic_damage_area_no_spot_sp_down(player_cast_context& c);
	void player_magic_damage_linear(player_cast_context& c);
	bool player_magic_ice_linear(player_cast_context& c);
	bool player_magic_inhibition(player_cast_context& c);
	void player_magic_tremor(player_cast_context& c);
	void player_magic_damage_area_no_spot(player_cast_context& c);
	void player_magic_sp_up_area(player_cast_context& c);
	bool player_magic_damage_linear_sp_down(player_cast_context& c);
	void player_magic_teleport(player_cast_context& c);
	bool player_magic_summon(player_cast_context& c);
	bool player_magic_create(player_cast_context& c);
	bool player_magic_protect(player_cast_context& c);
	bool player_magic_scan(player_cast_context& c);
	bool player_magic_hold(player_cast_context& c);
	bool player_magic_invisibility(player_cast_context& c);
	bool player_magic_create_dynamic(player_cast_context& c);
	bool player_magic_possession(player_cast_context& c);
	bool player_magic_confuse(player_cast_context& c);
	bool player_magic_poison(player_cast_context& c);
	bool player_magic_berserk(player_cast_context& c);
	void player_magic_damage_area_armor_break(player_cast_context& c);
	bool player_magic_resurrection(player_cast_context& c);
	bool player_magic_ice(player_cast_context& c);
	bool player_magic_delayed(player_cast_context& c);

	CGame* m_game = nullptr;
};
