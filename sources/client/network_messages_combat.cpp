#include "game.h"
#include "client_npc_config.h"
#include "fixed_text.h"
#include "floating_text_manager.h"
#include "inventory_manager.h"
#include "event_list_manager.h"
#include "build_flags.h"
#include "network_message_manager.h"
#include "screenshot.h"
#include "client_skills.h"
#include "packet/shared_packets.h"
#include "game/action/action_def.h"
#ifdef TESTER_ONLY
#include "dialog_box_item_creator.h"
#include "dialog_box_tester_menu.h"
#endif // TESTER_ONLY
#include "localization.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cmath>
#include <string>
#include <string_view>
#include <optional>
#include "screen_on_game.h"
#include "audio_manager.h"


using namespace hb::shared::action;
using namespace hb::shared::direction;

namespace NetworkMessageHandlers {
	/// <summary>Handles the player's death: stops the character and shows the attacker's name when the server sent one.</summary>
	/// <tags>death, killed, attacker</tags>
	/// <remarks>The 3.82 line names the killer (d-079); the two generic lines follow it, or show alone when the name is empty.</remarks>
	void HandleKilled(CGame* game, char* data, uint32_t msg_size)
	{
		game->m_player->m_Controller.action().on_killed();
		game->m_player->m_Controller.set_command(Type::stop);
		game->m_player->clear_pending_knockback();
		game->m_player->m_hp = 0;
		game->m_player->m_Controller.set_command(-1);
		game->on_game()->release_item_use();
		inventory_manager::get().release_all_replies();
		inventory_manager::get().drop_waiting_swaps();
		hb::client::clear_skill_using_status(game);
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyKilled>(data, msg_size);
		if (!pkt) return;
		std::string attacker_name;
		if (pkt->npc_name_key_size == 0)
		{
			attacker_name = hb::client::read_fixed_text(pkt->player_name);
		}
		else if (pkt->npc_name_key_size <= sizeof(pkt->npc_name_key))
		{
			const std::string_view key(pkt->npc_name_key, pkt->npc_name_key_size);
			if (key.starts_with("npc.") && hb::net::notice_wire::valid_localized_name_key(key))
				attacker_name = hb::client::get_npc_display_name(key);
		}
		if (!attacker_name.empty())
			event_list_manager::get().add_event(
				hb::client::tr("notice.combat.death.by_attacker", {{"attacker", attacker_name}}), 10);
		event_list_manager::get().add_event(hb::client::tr("notice.combat.death.restart_instruction"), 10);
		event_list_manager::get().add_event(hb::client::tr("notice.combat.death.exit_instruction"), 10);
	}

	/// <summary>Reads every bounded caption identity before the gameplay snapshot is applied.</summary>
	template <std::size_t N>
	static std::optional<std::array<std::string_view, N>> read_reward_caption_keys(
		std::string_view tail, const std::uint8_t* sizes)
	{
		std::array<std::string_view, N> keys;
		for (std::size_t i = 0; i < keys.size(); ++i)
		{
			if (tail.size() < sizes[i]) return std::nullopt;
			keys[i] = tail.substr(0, sizes[i]);
			if (!hb::net::notice_wire::valid_key(keys[i])) return std::nullopt;
			tail.remove_prefix(sizes[i]);
		}
		if (!tail.empty()) return std::nullopt;
		return keys;
	}

	void HandlePKcaptured(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyPKcaptured>(data, msg_size);
		if (!pkt) return;
		const auto keys = read_reward_caption_keys<3>({data + sizeof(*pkt), msg_size - sizeof(*pkt)}, pkt->caption_key_sizes);
		if (!keys) return;

		// This observation uses the historically named victim_pk_count wire field as the victim's level.
		const auto level = std::to_string(pkt->victim_pk_count);
		const auto pk_count = std::to_string(pkt->pk_count);
		const auto name = hb::client::read_fixed_text(pkt->victim_name);
		emit_combat_reward_caption(game, (*keys)[0], {{"level", level}, {"player_name", name}, {"pk_count", pk_count}});
		if (pkt->exp > game->m_player->m_exp)
		{
			// Both historical follow-up lines use the observed EXP increase, including the prize-gold line.
			const auto increase = std::to_string(pkt->exp - game->m_player->m_exp);
			emit_combat_reward_caption(game, (*keys)[1], {{"amount", increase}});
			emit_combat_reward_caption(game, (*keys)[2], {{"amount", increase}});
		}
	}

	void HandlePKpenalty(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyPKpenalty>(data, msg_size);
		if (!pkt) return;
		const auto keys = read_reward_caption_keys<2>({data + sizeof(*pkt), msg_size - sizeof(*pkt)}, pkt->caption_key_sizes);
		if (!keys) return;

		auto& player = *game->m_player;
		const int pk_count = static_cast<int>(pkt->pk_count);
		const auto count = std::to_string(pk_count);
		emit_combat_reward_caption(game, (*keys)[0], {{"count", count}});
		if (player.m_exp > pkt->exp)
		{
			const auto loss = std::to_string(player.m_exp - pkt->exp);
			emit_combat_reward_caption(game, (*keys)[1], {{"amount", loss}});
		}
		player.m_exp = pkt->exp;
		player.m_str = static_cast<int>(pkt->str);
		player.m_vit = static_cast<int>(pkt->vit);
		player.m_dex = static_cast<int>(pkt->dex);
		player.m_int = static_cast<int>(pkt->intel);
		player.m_mag = static_cast<int>(pkt->mag);
		player.m_charisma = static_cast<int>(pkt->chr);
		player.m_pk_count = pk_count;
	}

	void HandleEnemyKills(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyEnemyKills>(data, msg_size);
		if (!pkt) return;
		game->m_player->m_enemy_kill_count = pkt->count;
	}

	void HandleContribution(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifySimpleInt>(data, msg_size);
		if (!pkt) return;
		game->m_player->m_contribution = pkt->value;
	}

#ifdef TESTER_ONLY
	void HandleTesterItemSearchResult(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyTesterItemSearchResult>(data, msg_size);
		if (!pkt) return;

		auto* dlg = dynamic_cast<DialogBox_ItemCreator*>(
			game->get_dialog_box_manager().get_dialog_box(DialogBoxId::ItemCreator));
		if (dlg) dlg->receive_search_results(pkt);
	}

	void HandleTesterMapListResult(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyTesterMapListResult>(data, msg_size);
		if (!pkt) return;

		auto* dlg = dynamic_cast<DialogBox_TesterMenu*>(
			game->get_dialog_box_manager().get_dialog_box(DialogBoxId::TesterMenu));
		if (dlg) dlg->receive_map_list(pkt);
	}
#endif // TESTER_ONLY

	void HandleEnemyKillReward(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyEnemyKillReward>(data, msg_size);
		if (!pkt) return;
		const auto keys = read_reward_caption_keys<4>({data + sizeof(*pkt), msg_size - sizeof(*pkt)}, pkt->caption_key_sizes);
		if (!keys) return;

		auto& player = *game->m_player;
		const int enemy_kill_count = static_cast<int>(pkt->kill_count);
		const int war_contribution = pkt->war_contribution;
		if (war_contribution > player.m_war_contribution && !game->m_game_msg_list[21].empty())
		{
			const auto gain = std::to_string(war_contribution - player.m_war_contribution);
			emit_combat_reward_caption(game, (*keys)[3], {{"amount", gain}}, true);
		}
		player.m_war_contribution = war_contribution;

		const auto victim_name = hb::client::read_fixed_text(pkt->killer_name);
		emit_combat_reward_caption(game, (*keys)[0], {{"player_name", victim_name}});
		if (player.m_enemy_kill_count > enemy_kill_count)
		{
			const auto loss = std::to_string(player.m_enemy_kill_count - enemy_kill_count);
			emit_combat_reward_caption(game, (*keys)[1], {{"amount", loss}});
		}
		else if (player.m_enemy_kill_count < enemy_kill_count)
		{
			const auto gain = std::to_string(enemy_kill_count - player.m_enemy_kill_count);
			emit_combat_reward_caption(game, (*keys)[2], {{"amount", gain}});
		}

		player.m_exp = pkt->exp;
		player.m_enemy_kill_count = enemy_kill_count;
		audio_manager::get().play_game_sound(sound_type::effect, 23, 0);
		game->get_floating_text().remove_by_object_id(player.m_player_object_id);
		game->get_floating_text().add_notify_text(notify_text_type::enemy_kill, hb::client::tr("floating.combat.enemy_kill"),
			game->m_cur_time, player.m_player_object_id, game->m_map_data.get());
		hb::client::create_screen_shot(game);
	}

	void HandleDamageMove(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyDamageMove>(data, msg_size);
		if (!pkt) return;
		game->m_player->m_damage_move = pkt->dir;
		game->m_player->m_damage_move_amount = pkt->amount;
	}

	void HandleSuperAttackLeft(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifySuperAttackLeft>(data, msg_size);
		if (!pkt) return;
		game->m_player->m_super_attack_left = pkt->left;
	}

	void HandleSafeAttackMode(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifySafeAttackMode>(data, msg_size);
		if (!pkt) return;
		switch (pkt->enabled) {
		case 1:
			if (!game->m_player->m_is_safe_attack_mode) event_list_manager::get().add_event(hb::client::tr("notice.combat.safe_attack.enabled"), 10);
			game->m_player->m_is_safe_attack_mode = true;
			break;
		case 0:
			if (game->m_player->m_is_safe_attack_mode) event_list_manager::get().add_event(hb::client::tr("notice.combat.safe_attack.disabled"), 10);
			game->m_player->m_is_safe_attack_mode = false;
			break;
		}
	}

	void HandleSpellInterrupted(CGame* game, char* data, uint32_t msg_size)
	{
		if (is_interruptible(game->m_player->m_Controller.get_command()))
			game->m_player->m_Controller.set_command(Type::stop);
		game->on_game()->m_is_get_pointing_mode = false;
		game->on_game()->m_point_command_type = -1;
	}

	void set_ilusion_effect(CGame* game, int owner_h)
	{
		direction dir;

		game->on_game()->m_ilusion_owner_h = owner_h;

		std::string nameBuf_IE;
		game->m_map_data->get_owner_status_by_object_id(owner_h, &game->on_game()->m_ilusion_owner_type, &dir, &game->m_player->m_illusionAppearance, &game->m_player->m_illusionStatus, nameBuf_IE);
		(void)nameBuf_IE; // Unused
	}
}

