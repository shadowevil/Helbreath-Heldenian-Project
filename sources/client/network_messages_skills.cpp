#include "game.h"
#include "floating_text_manager.h"
#include "event_list_manager.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "dialog_box_skill.h"
#include "localization.h"
#include "server_text.h"
#include <cstdio>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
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

	void HandleMagicStudySuccess(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyMagicStudySuccess>(data, msg_size);
		if (!pkt || pkt->magic_id >= hb::shared::limits::MaxMagicType) return;
		game->m_player->m_magic_mastery[pkt->magic_id] = 1;
		audio_manager::get().play_game_sound(sound_type::effect, 23, 0);
	}

	void HandleSkillTrainSuccess(CGame* game, char* data, uint32_t msg_size)
	{
		char skill_num, skill_level;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifySkillTrainSuccess>(data, msg_size);
		if (!pkt) return;
		skill_num = static_cast<char>(pkt->skill_num);
		if (skill_num < 0 || skill_num >= hb::shared::limits::MaxSkillType) return;
		if (!game->m_skill_cfg_list[skill_num]) return;
		skill_level = static_cast<char>(pkt->skill_level);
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
		const std::string skill_name = hb::client::server_text::text(game->m_skill_cfg_list[skill_index]->m_name_key);
		const int level = game->m_skill_cfg_list[skill_index]->m_level;
		if (level < value)
		{
			const auto increase = std::to_string(value - level);
			txt = hb::client::tr("notice.skill.increased", {{"skill", skill_name}, {"change", increase}});
			event_list_manager::get().add_event(txt.c_str(), 10);
			audio_manager::get().play_game_sound(sound_type::effect, 23, 0);
			txt = hb::client::tr("floating.skill.increased", {{"skill", skill_name}, {"change", increase}});
			game->get_floating_text().add_notify_text(notify_text_type::skill_change, txt, game->m_cur_time,
				game->m_player->m_player_object_id, game->m_map_data.get());
		}
		else if (level > value)
		{
			txt = hb::client::tr("notice.skill.decreased", {{"skill", skill_name}, {"change", std::to_string(level - value)}});
			event_list_manager::get().add_event(txt.c_str(), 10);
			audio_manager::get().play_game_sound(sound_type::effect, 24, 0);
			txt = hb::client::tr("floating.skill.decreased", {{"skill", skill_name}, {"change", std::to_string(value - level)}});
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
		event_list_manager::get().add_event(hb::client::tr("notice.stats.change_succeeded"), 10);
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
		event_list_manager::get().add_event(hb::client::tr("notice.stats.change_failed"), 10);
	}

	void HandleSettingFailed(CGame* game, char* data, uint32_t msg_size)
	{
		event_list_manager::get().add_event(hb::client::tr("notice.stats.change_failed"), 10);
		game->m_player->m_lu_str = game->m_player->m_lu_vit = game->m_player->m_lu_dex = game->m_player->m_lu_int = game->m_player->m_lu_mag = game->m_player->m_lu_char = 0;
	}

	struct ability_captions
	{
		std::string primary;
		std::string detail;
		std::int16_t display_amount = 0;
	};

	/// <summary>Holds accepted caption pairs until the first server catalog is published.</summary>
	static std::deque<ability_captions>& pending_ability_captions()
	{
		static std::deque<ability_captions> pending;
		return pending;
	}

	/// <summary>Displays the cue and detail in packet order against the published catalog.</summary>
	static void display_ability_captions(std::string_view primary, std::string_view detail, std::int16_t display_amount)
	{
		namespace server_text = hb::client::server_text;
		const std::string amount = std::to_string(display_amount);
		const auto display = [&amount](std::string_view key)
		{
			if (!key.empty())
			{
				const auto text = server_text::format(key, {{"seconds", amount}, {"minutes", amount}, {"text", {}}});
				event_list_manager::get().add_event(text, 10);
			}
		};
		display(primary);
		display(detail);
	}

	void clear_pending_ability_captions()
	{
		pending_ability_captions().clear();
	}

	void flush_pending_ability_captions()
	{
		if (!hb::client::server_text::has_published_catalog()) return;
		auto& pending = pending_ability_captions();
		for (const auto& captions : pending)
			display_ability_captions(captions.primary, captions.detail, captions.display_amount);
		pending.clear();
	}

	/// <summary>Applies typed ability state, then presents only captions selected by the local state transition.</summary>
	void HandleSpecialAbilityStatus(CGame* game, char* data, uint32_t msg_size)
	{
		namespace ability_status = hb::net::special_ability_status;
		const auto* packet = hb::net::PacketCast<hb::net::PacketNotifySpecialAbilityStatus>(data, msg_size);
		if (!packet || msg_size != sizeof(*packet) + packet->primary_key_size + packet->detail_key_size
			|| packet->status_type < ability_status::activated || packet->status_type > ability_status::ready)
			return;

		const std::string_view primary{data + sizeof(*packet), packet->primary_key_size};
		const std::string_view detail{primary.data() + primary.size(), packet->detail_key_size};
		const auto status = static_cast<ability_status::type>(packet->status_type);
		if (primary.empty() != (status == ability_status::angel)
			|| (status == ability_status::activated && detail.empty())
			|| (status != ability_status::activated && status != ability_status::equipped && !detail.empty())
			|| (!primary.empty() && !hb::net::notice_wire::valid_key(primary))
			|| (!detail.empty() && !hb::net::notice_wire::valid_key(detail)))
			return;

		auto* screen = game->on_game();
		if (screen == nullptr || !game->m_player) return;
		auto& player = *game->m_player;
		bool show_captions = true;
		switch (status)
		{
		case ability_status::activated:
			audio_manager::get().play_game_sound(sound_type::effect, 35, 0);
			break;
		case ability_status::equipped:
			show_captions = player.m_special_ability_type != packet->ability_type;
			if (show_captions)
				audio_manager::get().play_game_sound(sound_type::effect, 34, 0);
			player.m_special_ability_type = packet->ability_type;
			screen->m_special_ability_setting_time = game->m_cur_time;
			player.m_special_ability_time_left_sec = packet->seconds_left;
			break;
		case ability_status::expired:
			player.m_is_special_ability_enabled = false;
			screen->m_special_ability_setting_time = game->m_cur_time;
			player.m_special_ability_time_left_sec = packet->seconds_left;
			break;
		case ability_status::released:
			player.m_special_ability_type = 0;
			break;
		case ability_status::angel:
			audio_manager::get().play_game_sound(sound_type::effect, 52, 0);
			return;
		case ability_status::ready:
			show_captions = !player.m_is_special_ability_enabled;
			if (show_captions)
				audio_manager::get().play_game_sound(sound_type::effect, 30, 5);
			player.m_is_special_ability_enabled = true;
			break;
		}

		if (!show_captions) return;
		if (hb::client::server_text::has_published_catalog())
			display_ability_captions(primary, detail, packet->display_amount);
		else
		{
			constexpr std::size_t max_pending = 32;
			auto& pending = pending_ability_captions();
			if (pending.size() < max_pending)
				pending.push_back({std::string(primary), std::string(detail), packet->display_amount});
		}
	}
}
