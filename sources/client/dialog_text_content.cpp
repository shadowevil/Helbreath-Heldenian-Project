#include "dialog_text_content.h"
#include "game.h"
#include "localization.h"
#include "screen_on_game.h"

#include <array>
#include <cstddef>

namespace hb::client
{
	constexpr std::array<std::string_view, 14> crusade_dialog_keys{
		"crusade.start.neutral",
		"crusade.start.aresden",
		"crusade.start.elvine",
		"crusade.guide.soldier",
		"crusade.guide.soldier_teleport",
		"crusade.guide.constructor",
		"crusade.guide.constructor_build",
		"crusade.guide.constructor_teleport",
		"crusade.guide.commander",
		"crusade.guide.commander_set_teleport",
		"crusade.guide.commander_teleport",
		"crusade.guide.commander_recall",
		"crusade.guide.commander_set_build",
		"crusade.guide.jobs",
	};

	constexpr std::array<std::string_view, 13> help_dialog_keys{
		"help.story.text",
		"help.movement.text",
		"help.combat.text",
		"help.interface.text",
		"help.magic.text",
		"help.points_and_skills.text",
		"help.guild.text",
		"help.items.text",
		"help.communication.text",
		"help.crusade.text",
		"help.commands.text",
		"help.faq.text",
		"help.beginner_guide.text",
	};

	constexpr std::array<std::string_view, 93> game_message_keys{
		"crusade.game_message.aresden_s_grand_magic_generator_was_activated_soon_the_magic",
		"crusade.game_message.soon_meteor_strike_bombing_will_start_evacuate",
		"crusade.game_message.it_s_about_the_elvine_s_magic_attack",
		"crusade.game_message.aresden_s_damage_content",
		"crusade.game_message.quantity_of_building_destroyed",
		"crusade.game_message.building_damaged",
		"crusade.game_message.quantity_of_death",
		"crusade.game_message.it_s_about_the_aresden_s_magic_attack",
		"crusade.game_message.elvine_s_damage_content",
		"crusade.game_message.the_battle_has_started_between_aresden_and_elvine",
		"crusade.game_message.aresden_s_grand_magic_generator_was_activated",
		"crusade.game_message.elvine_s_grand_magic_generator_was_activated",
		"crusade.game_message.limit_of_buildings_destroy_one_and_rebuild",
		"crusade.game_message.warfare_unit_recall_points",
		"crusade.game_message.the_commander_didn_t_set_the_build_position_yet",
		"crusade.game_message.the_commander_didn_t_set_the_teleport_location_yet",
		"crusade.game_message.you_can_not_use_this_ability_indicated_on_the_map",
		"crusade.game_message.meteor_strike",
		"crusade.game_message.you_are_too_close_with_the_other_building_select_another",
		"crusade.game_message.you_can_only_construct_the_building_near_the_mark_move",
		"crusade.game_message.construction_quantity_limit",
		"crusade.game_message.all_out_war_contribution",
		"crusade.game_message.congratulations_your_nation",
		"crusade.game_message.was_victory_in_the_battle",
		"crusade.game_message.as_a_victorious_citizen",
		"crusade.game_message.you_will_receive",
		"crusade.game_message.a_prize",
		"crusade.game_message.experience_point_of_the_battle_contribution",
		"crusade.game_message.unfortunately_your_country",
		"crusade.game_message.have_lost_the_all_out_war",
		"crusade.game_message.as_a_losser_citizen",
		"crusade.game_message.the_prize_that_accomplishes",
		"crusade.game_message.will_not_be_given",
		"crusade.game_message.i_hope_you_to_win",
		"crusade.game_message.in_the_next_battle",
		"crusade.game_message.all_out_war_finished",
		"crusade.game_message.there_was_a_draw_in_the",
		"crusade.game_message.battle",
		"crusade.game_message.aresden_was_victorious",
		"crusade.game_message.and_put_an_end_to_the_war",
		"crusade.game_message.elvine_was_victorious",
		"crusade.game_message.and_put_an_end_to_the_war",
		"crusade.game_message.congratulations",
		"crusade.game_message.as_a_victorious_citizen",
		"crusade.game_message.you_will_receive",
		"crusade.game_message.a_prize",
		"crusade.game_message.unfortunately",
		"crusade.game_message.as_a_losser_citizen",
		"crusade.game_message.the_prize_that_accomplishes",
		"crusade.game_message.will_not_be_given",
		"crusade.game_message.the_battle_that_you_have_participated",
		"crusade.game_message.is_already_finished",
		"crusade.game_message.done",
		"crusade.game_message.you_must_connect_after_finishing",
		"crusade.game_message.the_previous_and_before_starting",
		"crusade.game_message.the_next_battle_so_you_can_receive",
		"crusade.game_message.the_prize",
		"crusade.game_message.the_elvine_aresden_war_have_finished",
		"crusade.game_message.buildings_left",
		"crusade.game_message.you_didn_t_damage_the_enemy_building",
		"crusade.game_message.with_the_magic_attack_you_must_infiltrate",
		"crusade.game_message.to_the_enemy_country_and_destroy",
		"crusade.game_message.the_magic_shield_generator",
		"crusade.game_message.you_have_destroyed_the_enemy_s_building",
		"crusade.game_message.if_you_destroy_all_buildings_you_have_the",
		"crusade.game_message.posibility_to_win_in_the_battle",
		"crusade.game_message.you_damaged_the_enemy_s_building_with",
		"crusade.game_message.the_magic_attack_if_you_continue",
		"crusade.game_message.the_enemy_s_building_will_be_destroyed",
		"crusade.game_message.the_enemy_s_magic_attack_didn_t_give",
		"crusade.game_message.any_damage_in_our_forces_building",
		"crusade.game_message.if_you_want_to_stop_enemies_attack",
		"crusade.game_message.you_must_destroy_enemy_s_mana_collectors",
		"crusade.game_message.in_the_middleland_near_the_magic_stone",
		"crusade.game_message.near_the_mana_stone",
		"crusade.game_message.the_enemy_s_attack_have_destroyed",
		"crusade.game_message.our_forces_buildings",
		"crusade.game_message.if_all_buildings",
		"crusade.game_message.are_destroyed_you_will_fail_to_victory",
		"crusade.game_message.in_the_all_out_war_to_stop_their_attack",
		"crusade.game_message.you_must_destroy_the_mana_collector_situated",
		"crusade.game_message.in_the_middleland_near",
		"crusade.game_message.to_the_mana_stone",
		"crusade.game_message.our_buildings_were_damaged_by",
		"crusade.game_message.the_enemly_forces_if_all",
		"crusade.game_message.buildings_are_destroyed",
		"crusade.game_message.you_will_fail_to_victory",
		"crusade.game_message.to_stop_enemy_s_attack_you",
		"crusade.game_message.must_destroy_the_enemy_s_mana",
		"crusade.game_message.collector_near_the_mana_stone",
		"crusade.game_message.situated_in_the_middleland",
		"crusade.game_message.elvine_s_grand_magic_generator_was_activated_soon_the_magic",
		"crusade.game_message.quest_has_started_you_can_see_quest_info_by_pressing",
	};

	/// <summary>Loads a localized guide for the existing dialog ID.</summary>
	void load_text_dlg_contents(CGame* game, int type)
	{
		constexpr int first_crusade_dialog = 800;
		constexpr int first_help_dialog = 900;
		const int crusade_index = type - first_crusade_dialog;
		const int help_index = type - first_help_dialog;
		std::string_view key;
		if (crusade_index >= 0 && crusade_index < static_cast<int>(crusade_dialog_keys.size()))
			key = crusade_dialog_keys[crusade_index];
		else if (help_index >= 0 && help_index < static_cast<int>(help_dialog_keys.size()))
			key = help_dialog_keys[help_index];
		set_dialog_text(game, key.empty() ? std::string_view{} : std::string_view{tr(key)});
	}

	/// <summary>Replaces dialog lines with the supplied text.</summary>
	void set_dialog_text(CGame* game, std::string_view text)
	{
		auto& lines = game->on_game()->m_msg_text_list;
		for (auto& line : lines)
			line.clear();
		std::size_t index = 0;
		for (auto line : split_lines(text))
		{
			if (index == lines.size()) break;
			if (line.ends_with('\r')) line.remove_suffix(1);
			if (!line.empty()) lines[index++] = line;
		}
	}

	/// <summary>Resolves the legacy game message indices from the localization catalog.</summary>
	void load_game_msg_text_contents(CGame* game)
	{
		auto& messages = game->m_game_msg_list;
		static_assert(game_message_keys.size() <= std::tuple_size_v<decltype(CGame::m_game_msg_list)>);
		for (std::size_t index = 0; index < game_message_keys.size(); ++index)
		{
			const auto key = game_message_keys[index];
			messages[index] = key.empty() ? std::string{} : tr(key);
		}
	}
}
