#include "game.h"
#include "fixed_text.h"
#include "floating_text_manager.h"
#include "event_list_manager.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "dialog_box_skill.h"
#include "lan_eng.h"
#include "localization.h"
#include <string_view>
#include <cstdio>
#include <cmath>
#include <format>
#include <string>
#include "screen_on_game.h"
#include "audio_manager.h"

namespace NetworkMessageHandlers {
	void HandleDownSkillIndexSet(CGame* game, char* data, uint32_t msg_size)
	{
		short skill_index;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyDownSkillIndexSet>(data, msg_size);
		if (!pkt) return;
		skill_index = static_cast<short>(pkt->skill_index);
		game->on_game()->m_down_skill_index = skill_index;
		auto* skill_dlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_Skill>(DialogBoxId::Skill);
		if (skill_dlg) skill_dlg->m_is_down_skill_pending = false;
	}

	void HandleMagicStudyFail(CGame* game, char* data, uint32_t msg_size)
	{
		char magic_num, fail_code;
		std::string txt;
		int cost, req_int;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyMagicStudyFail>(data, msg_size);
		if (!pkt) return;
		fail_code = static_cast<char>(pkt->result);
		magic_num = static_cast<char>(pkt->magic_id);
		const std::string_view name = hb::client::read_fixed_text(pkt->magic_name);
		cost = pkt->cost;
		req_int = pkt->req_int;

		if (cost > 0)
		{
			txt = std::format(NOTIFYMSG_MAGICSTUDY_FAIL1, name);
			event_list_manager::get().add_event(txt.c_str(), 10);
		}
		else
		{
			txt = std::format(NOTIFYMSG_MAGICSTUDY_FAIL2, name);
			event_list_manager::get().add_event(txt.c_str(), 10);
			txt = std::format(NOTIFYMSG_MAGICSTUDY_FAIL3, req_int);
			event_list_manager::get().add_event(txt.c_str(), 10);
		}
	}

	void HandleMagicStudySuccess(CGame* game, char* data, uint32_t msg_size)
	{
		char magic_num;
		std::string txt;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyMagicStudySuccess>(data, msg_size);
		if (!pkt) return;
		magic_num = static_cast<char>(pkt->magic_id);
		if (magic_num < 0 || magic_num >= hb::shared::limits::MaxMagicType) return;
		game->m_player->m_magic_mastery[magic_num] = 1;
		const std::string_view name = hb::client::read_fixed_text(pkt->magic_name);
		txt = std::format(NOTIFYMSG_MAGICSTUDY_SUCCESS1, name);
		event_list_manager::get().add_event(txt.c_str(), 10);
		audio_manager::get().play_game_sound(sound_type::effect, 23, 0);
	}

	void HandleSkillTrainSuccess(CGame* game, char* data, uint32_t msg_size)
	{
		char skill_num, skill_level;
		std::string temp;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifySkillTrainSuccess>(data, msg_size);
		if (!pkt) return;
		skill_num = static_cast<char>(pkt->skill_num);
		if (skill_num < 0 || skill_num >= hb::shared::limits::MaxSkillType) return;
		if (!game->m_skill_cfg_list[skill_num]) return;
		skill_level = static_cast<char>(pkt->skill_level);
		temp = std::format(NOTIFYMSG_SKILL_TRAIN_SUCCESS1, game->m_skill_cfg_list[skill_num]->m_name, static_cast<int>(skill_level));
		event_list_manager::get().add_event(temp.c_str(), 10);
		game->m_skill_cfg_list[skill_num]->m_level = skill_level;
		game->m_player->m_skill_mastery[skill_num] = static_cast<unsigned char>(skill_level);
		audio_manager::get().play_game_sound(sound_type::effect, 23, 0);
	}

	void HandleSkill(CGame* game, char* data, uint32_t msg_size)
	{
		short skill_index, value;
		std::string txt;

		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifySkill>(data, msg_size);
		if (!pkt) return;
		skill_index = static_cast<short>(pkt->skill_index);
		if (skill_index < 0 || skill_index >= hb::shared::limits::MaxSkillType) return;
		if (!game->m_skill_cfg_list[skill_index]) return;
		value = static_cast<short>(pkt->skill_value);
		game->get_floating_text().remove_by_object_id(game->m_player->m_player_object_id);
		if (game->m_skill_cfg_list[skill_index]->m_level < value)
		{
			txt = std::format(NOTIFYMSG_SKILL1, game->m_skill_cfg_list[skill_index]->m_name, value - game->m_skill_cfg_list[skill_index]->m_level);
			event_list_manager::get().add_event(txt.c_str(), 10);
			audio_manager::get().play_game_sound(sound_type::effect, 23, 0);
			txt = std::format("{} +{}%", game->m_skill_cfg_list[skill_index]->m_name, value - game->m_skill_cfg_list[skill_index]->m_level);
			game->get_floating_text().add_notify_text(notify_text_type::skill_change, txt, game->m_cur_time,
				game->m_player->m_player_object_id, game->m_map_data.get());
		}
		else if (game->m_skill_cfg_list[skill_index]->m_level > value) {
			txt = std::format(NOTIFYMSG_SKILL2, game->m_skill_cfg_list[skill_index]->m_name, game->m_skill_cfg_list[skill_index]->m_level - value);
			event_list_manager::get().add_event(txt.c_str(), 10);
			audio_manager::get().play_game_sound(sound_type::effect, 24, 0);
			txt = std::format("{} -{}%", game->m_skill_cfg_list[skill_index]->m_name, value - game->m_skill_cfg_list[skill_index]->m_level);
			game->get_floating_text().add_notify_text(notify_text_type::skill_change, txt, game->m_cur_time,
				game->m_player->m_player_object_id, game->m_map_data.get());
		}
		game->m_skill_cfg_list[skill_index]->m_level = value;
		game->m_player->m_skill_mastery[skill_index] = static_cast<unsigned char>(value);
	}

	void HandleSkillUsingEnd(CGame* game, char* data, uint32_t msg_size)
	{
		uint16_t result;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifySkillUsingEnd>(data, msg_size);
		if (!pkt) return;
		result = pkt->result;
		switch (result) {
		case 0:
			event_list_manager::get().add_event(hb::client::tr("notice.skill.ability_failed"), 10);
			break;
		case 1:
			event_list_manager::get().add_event(hb::client::tr("notice.skill.ability_succeeded"), 10);
			break;
		}
		game->on_game()->m_skill_using_status = false;
	}

	void HandleMagicEffectOn(CGame* game, char* data, uint32_t msg_size)
	{
		short  magic_type, magic_effect, owner_h;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyMagicEffect>(data, msg_size);
		if (!pkt) return;
		magic_type = static_cast<short>(pkt->magic_type);
		magic_effect = static_cast<short>(pkt->effect);
		owner_h = static_cast<short>(pkt->owner);
		switch (magic_type) {
		case hb::shared::magic::Protect:
			switch (magic_effect) {
			case 1: // "You are completely protected from arrows!"
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.arrow_protection.applied"), 10);
				break;
			case 2: // "You are protected from magic!"
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.magic_protection.applied"), 10);
				break;
			case 3: // "Defense ratio increased by a magic shield!"
			case 4: // "Defense ratio increased by a magic shield!"
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.defense_shield.applied"), 10);
				break;
			case 5: // "You are completely protected from magic!"
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.absolute_magic_protection.applied"), 10);
				break;
			}
			break;

		case hb::shared::magic::HoldObject:
			switch (magic_effect) {
			case 1: // "You were bounded by a Hold Person spell! Unable to move!"
				game->m_player->m_paralyze = true;
				game->on_game()->on_logout_effect();
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.hold_person.applied"), 10);
				break;
			case 2: // "You were bounded by a Paralysis spell! Unable to move!"
				game->m_player->m_paralyze = true;
				game->on_game()->on_logout_effect();
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.paralysis.applied"), 10);
				break;
			}
			break;

		case hb::shared::magic::Invisibility:
			switch (magic_effect) {
			case 1: // "You are now invisible, no one can see you!"
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.invisibility.applied"), 10);
				break;
			}
			break;

		case hb::shared::magic::Confuse:
			switch (magic_effect) {
			case 1:	// Confuse Language "No one understands you because of language confusion magic!"
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.language_confusion.applied"), 10);
				break;

			case 2: // Confusion "Confusion magic casted, impossible to determine player allegience."
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.allegiance_confusion.applied"), 10);
				game->m_player->m_is_confusion = true;
				break;

			case 3:	// Illusion "Illusion magic casted, impossible to tell who is who!"
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.illusion.applied"), 10);
				set_ilusion_effect(game, owner_h);
				break;

			case 4:	// IllusionMouvement "You are thrown into confusion, and you are flustered yourself." // snoopy
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.disorientation.applied"), 10);
				game->m_illusion_mvt = true;
				break;
			}
			break;

		case hb::shared::magic::Poison:
			event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.poison.applied"), 10);
			game->m_player->m_is_poisoned = true;
			game->on_game()->on_logout_effect();
			break;

		case hb::shared::magic::Berserk:
			switch (magic_effect) {
			case 1:
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.berserk.applied"), 10);
				break;
			}
			break;

		case hb::shared::magic::Polymorph:
			switch (magic_effect) {
			case 1:
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.transformation.applied"), 10);
				break;
			}
			break;

		case hb::shared::magic::Ice:
			event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.freeze.applied"), 10);
			break;
		}
	}

	void HandleMagicEffectOff(CGame* game, char* data, uint32_t msg_size)
	{
		short  magic_type, magic_effect;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyMagicEffect>(data, msg_size);
		if (!pkt) return;
		magic_type = static_cast<short>(pkt->magic_type);
		magic_effect = static_cast<short>(pkt->effect);
		switch (magic_type) {
		case hb::shared::magic::Protect:
			switch (magic_effect) {
			case 1: // "Protection from arrows has vanished."
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.arrow_protection.expired"), 10);
				break;
			case 2:	// "Protection from magic has vanished."
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.magic_protection.expired"), 10);
				break;
			case 3:	// "Defense shield effect has vanished."
			case 4:	// "Defense shield effect has vanished."
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.defense_shield.expired"), 10);
				break;
			case 5:	// "Absolute Magic Protection has been vanished."
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.absolute_magic_protection.expired"), 10);
				break;
			}
			break;

		case hb::shared::magic::HoldObject:
			switch (magic_effect) {
			case 1:	// "Hold person magic effect has vanished."
				game->m_player->m_paralyze = false;
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.hold_person.expired"), 10);
				break;

			case 2:	// "Paralysis magic effect has vanished."
				game->m_player->m_paralyze = false;
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.paralysis.expired"), 10);
				break;
			}
			break;

		case hb::shared::magic::Invisibility:
			switch (magic_effect) {
			case 1:	// "Invisibility magic effect has vanished."
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.invisibility.expired"), 10);
				break;
			}
			break;

		case hb::shared::magic::Confuse:
			switch (magic_effect) {
			case 1:	// "Language confuse magic effect has vanished."
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.language_confusion.expired"), 10);
				break;
			case 2:	// "Confusion magic has vanished."
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.allegiance_confusion.expired"), 10);
				game->m_player->m_is_confusion = false;
				break;
			case 3:	// "Illusion magic has vanished."
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.illusion.expired"), 10);
				game->on_game()->m_ilusion_owner_h = 0;
				break;
			case 4:	// "At last, you gather your senses." // snoopy
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.disorientation.expired"), 10);
				game->m_illusion_mvt = false;
				break;
			}
			break;

		case hb::shared::magic::Poison:
			game->m_player->m_is_poisoned = false;
			break;

		case hb::shared::magic::Berserk:
			switch (magic_effect) {
			case 1:
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.berserk.expired"), 10);
				break;
			}
			break;

		case hb::shared::magic::Polymorph:
			switch (magic_effect) {
			case 1:
				event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.transformation.expired"), 10);
				break;
			}
			break;

		case hb::shared::magic::Ice:
			event_list_manager::get().add_event(hb::client::tr("notice.magic_effect.freeze.expired"), 10);
			break;
		}
	}

	void HandleStateChangeSuccess(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyStatSnapshot>(data, msg_size);
		if (!pkt) return;
		apply_stat_snapshot(game, *pkt);
		game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::ChangeStatsMajestic);
		game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::LevelUpSetting, 0, 0, 0);
		event_list_manager::get().add_event("Your stat has been changed.", 10);
	}

	void HandleForceMasteryRefresh(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyMasterySnapshot>(data, msg_size);
		if (!pkt) return;
		for (int i = 0; i < hb::shared::limits::MaxMagicType; i++)
			game->m_player->m_magic_mastery[i] = pkt->magic_mastery[i];
		for (int i = 0; i < hb::shared::limits::MaxSkillType; i++)
		{
			game->m_player->m_skill_mastery[i] = pkt->skill_mastery[i];
			if (game->m_skill_cfg_list[i] != 0)
				game->m_skill_cfg_list[i]->m_level = pkt->skill_mastery[i];
		}
	}

	void HandleStateChangeFailed(CGame* game, char* data, uint32_t msg_size)
	{
		game->m_player->m_lu_str = game->m_player->m_lu_vit = game->m_player->m_lu_dex = game->m_player->m_lu_int = game->m_player->m_lu_mag = game->m_player->m_lu_char = 0;
		game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::ChangeStatsMajestic);
		event_list_manager::get().add_event("Your stat has not been changed.", 10);
	}

	void HandleSettingFailed(CGame* game, char* data, uint32_t msg_size)
	{
		event_list_manager::get().add_event("Your stat has not been changed.", 10);
		game->m_player->m_lu_str = game->m_player->m_lu_vit = game->m_player->m_lu_dex = game->m_player->m_lu_int = game->m_player->m_lu_mag = game->m_player->m_lu_char = 0;
	}

	void HandleSpecialAbilityStatus(CGame* game, char* data, uint32_t msg_size)
	{
		std::string G_cTxt;
		short v1, v2, v3;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifySpecialAbilityStatus>(data, msg_size);
		if (!pkt) return;
		v1 = pkt->status_type;
		v2 = pkt->ability_type;
		v3 = pkt->seconds_left;

		if (v1 == 1) // Use SA
		{
			audio_manager::get().play_game_sound(sound_type::effect, 35, 0);
			event_list_manager::get().add_event(hb::client::tr("notice.ability.use"), 10);
			switch (v2) {
			case 1: G_cTxt = std::format(NOTIFY_MSG_HANDLER5, v3); break;
			case 2: G_cTxt = std::format(NOTIFY_MSG_HANDLER6, v3); break;
			case 3: G_cTxt = std::format(NOTIFY_MSG_HANDLER7, v3); break;
			case 4: G_cTxt = std::format(NOTIFY_MSG_HANDLER8, v3); break;
			case 5: G_cTxt = std::format(NOTIFY_MSG_HANDLER9, v3); break;
			case 50:G_cTxt = std::format(NOTIFY_MSG_HANDLER10, v3); break;
			case 51:G_cTxt = std::format(NOTIFY_MSG_HANDLER11, v3); break;
			case 52:G_cTxt = std::format(NOTIFY_MSG_HANDLER12, v3); break;
			case 55: 
				if (v3 > 90)
					G_cTxt = std::format("You cast a powerfull incantation, you can't use it again before {} minutes.", v3 / 60);
				else
					G_cTxt = std::format("You cast a powerfull incantation, you can't use it again before {} seconds.", v3);
				break;
			}
			event_list_manager::get().add_event(G_cTxt.c_str(), 10);
		}
		else if (v1 == 2) // Finished using
		{
			if (game->m_player->m_special_ability_type != static_cast<int>(v2))
			{
				audio_manager::get().play_game_sound(sound_type::effect, 34, 0);
				event_list_manager::get().add_event(hb::client::tr("notice.ability.ready"), 10);
				if (v3 >= 60)
				{
					switch (v2) {
					case 1: G_cTxt = std::format(NOTIFY_MSG_HANDLER14, v3 / 60); event_list_manager::get().add_event(G_cTxt.c_str(), 10); break;
					case 2: G_cTxt = std::format(NOTIFY_MSG_HANDLER15, v3 / 60); event_list_manager::get().add_event(G_cTxt.c_str(), 10); break;
					case 3: G_cTxt = std::format(NOTIFY_MSG_HANDLER16, v3 / 60); event_list_manager::get().add_event(G_cTxt.c_str(), 10); break;
					case 4: G_cTxt = std::format(NOTIFY_MSG_HANDLER17, v3 / 60); event_list_manager::get().add_event(G_cTxt.c_str(), 10); break;
					case 5: G_cTxt = std::format(NOTIFY_MSG_HANDLER18, v3 / 60); event_list_manager::get().add_event(G_cTxt.c_str(), 10); break;
					case 50:G_cTxt = std::format(NOTIFY_MSG_HANDLER19, v3 / 60); event_list_manager::get().add_event(G_cTxt.c_str(), 10); break;
					case 51:G_cTxt = std::format(NOTIFY_MSG_HANDLER20, v3 / 60); event_list_manager::get().add_event(G_cTxt.c_str(), 10); break;
					case 52:G_cTxt = std::format(NOTIFY_MSG_HANDLER21, v3 / 60); event_list_manager::get().add_event(G_cTxt.c_str(), 10); break;
					}
				}
				else
				{
					switch (v2) {
					case 1: G_cTxt = std::format(NOTIFY_MSG_HANDLER22, v3); event_list_manager::get().add_event(G_cTxt.c_str(), 10); break;
					case 2: G_cTxt = std::format(NOTIFY_MSG_HANDLER23, v3); event_list_manager::get().add_event(G_cTxt.c_str(), 10); break;
					case 3: G_cTxt = std::format(NOTIFY_MSG_HANDLER24, v3); event_list_manager::get().add_event(G_cTxt.c_str(), 10); break;
					case 4: G_cTxt = std::format(NOTIFY_MSG_HANDLER25, v3); event_list_manager::get().add_event(G_cTxt.c_str(), 10); break;
					case 5: G_cTxt = std::format(NOTIFY_MSG_HANDLER26, v3); event_list_manager::get().add_event(G_cTxt.c_str(), 10); break;
					case 50:G_cTxt = std::format(NOTIFY_MSG_HANDLER27, v3); event_list_manager::get().add_event(G_cTxt.c_str(), 10); break;
					case 51:G_cTxt = std::format(NOTIFY_MSG_HANDLER28, v3); event_list_manager::get().add_event(G_cTxt.c_str(), 10); break;
					case 52:G_cTxt = std::format(NOTIFY_MSG_HANDLER29, v3); event_list_manager::get().add_event(G_cTxt.c_str(), 10); break;
					}
				}
			}
			game->m_player->m_special_ability_type = static_cast<int>(v2);
			game->on_game()->m_special_ability_setting_time = game->m_cur_time;
			game->m_player->m_special_ability_time_left_sec = static_cast<int>(v3);
		}
		else if (v1 == 3)  // End of using time
		{
			game->m_player->m_is_special_ability_enabled = false;
			game->on_game()->m_special_ability_setting_time = game->m_cur_time;
			if (v3 == 0)
			{
				game->m_player->m_special_ability_time_left_sec = 1200;
				event_list_manager::get().add_event(hb::client::tr("notice.ability.expired_fixed_cooldown"), 10);
			}
			else
			{
				game->m_player->m_special_ability_time_left_sec = static_cast<int>(v3);
				if (v3 > 90)
					G_cTxt = std::format("Special ability has run out! Will be available in {} minutes.", v3 / 60);
				else G_cTxt = std::format("Special ability has run out! Will be available in {} seconds.", v3);
				event_list_manager::get().add_event(G_cTxt.c_str(), 10);
			}
		}
		else if (v1 == 4) // Unequiped the SA item
		{
			event_list_manager::get().add_event(hb::client::tr("notice.ability.released"), 10);
			game->m_player->m_special_ability_type = 0;
		}
		else if (v1 == 5) // Angel
		{
			audio_manager::get().play_game_sound(sound_type::effect, 52, 0); 
		}
	}

	void HandleSpecialAbilityEnabled(CGame* game, char* data, uint32_t msg_size)
	{
		if (game->m_player->m_is_special_ability_enabled == false) {
			audio_manager::get().play_game_sound(sound_type::effect, 30, 5);
			event_list_manager::get().add_event(hb::client::tr("notice.ability.cooldown_finished"), 10);
		}
		game->m_player->m_is_special_ability_enabled = true;
	}
}
