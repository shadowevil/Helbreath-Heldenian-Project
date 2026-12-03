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
#include "lan_eng.h"
#include "localization.h"
#include <cstdio>
#include <cmath>
#include <format>
#include <string>
#include <string_view>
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

	void HandlePKcaptured(CGame* game, char* data, uint32_t msg_size)
	{
		uint32_t exp, reward_gold;
		int     p_kcount, level;
		std::string txt;

		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyPKcaptured>(data, msg_size);
		if (!pkt) return;
		p_kcount = pkt->pk_count;
		level = pkt->victim_pk_count;
		std::string name(hb::client::read_fixed_text(pkt->victim_name));
		reward_gold = pkt->reward_gold;
		exp = pkt->exp;
		txt = std::format(NOTIFYMSG_PK_CAPTURED1, level, name, p_kcount);
		event_list_manager::get().add_event(txt.c_str(), 10);
		if (exp > static_cast<uint32_t>(game->m_player->m_exp))
		{
			event_list_manager::get().add_event(hb::client::tr("notice.stats.experience_increased",
				{{"amount", std::to_string(exp - game->m_player->m_exp)}}), 10);
			txt = std::format(NOTIFYMSG_PK_CAPTURED3, exp - game->m_player->m_exp);
			event_list_manager::get().add_event(txt.c_str(), 10);
		}
	}

	void HandlePKpenalty(CGame* game, char* data, uint32_t msg_size)
	{
		uint32_t exp;
		int     p_kcount, str, vit, dex, iInt, mag, chr;
		std::string txt;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyPKpenalty>(data, msg_size);
		if (!pkt) return;
		exp = pkt->exp;
		str = pkt->str;
		vit = pkt->vit;
		dex = pkt->dex;
		iInt = pkt->intel;
		mag = pkt->mag;
		chr = pkt->chr;
		p_kcount = pkt->pk_count;
		txt = std::format(NOTIFYMSG_PK_PENALTY1, p_kcount);
		event_list_manager::get().add_event(txt.c_str(), 10);
		if (game->m_player->m_exp > exp)
		{
			txt = std::format(NOTIFYMSG_PK_PENALTY2, game->m_player->m_exp - exp);
			event_list_manager::get().add_event(txt.c_str(), 10);
		}
		game->m_player->m_exp = exp;
		game->m_player->m_str = str;
		game->m_player->m_vit = vit;
		game->m_player->m_dex = dex;
		game->m_player->m_int = iInt;
		game->m_player->m_mag = mag;
		game->m_player->m_charisma = chr;
		game->m_player->m_pk_count = p_kcount;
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
		uint32_t exp;
		std::string txt;

		int   enemy_kill_count, war_contribution;

		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyEnemyKillReward>(data, msg_size);
		if (!pkt) return;

		exp = pkt->exp;
		enemy_kill_count = static_cast<int>(pkt->kill_count);
		std::string name(hb::client::read_fixed_text(pkt->killer_name));
		war_contribution = pkt->war_contribution;

		if (war_contribution > game->m_player->m_war_contribution && !game->m_game_msg_list[21].empty())
		{
			std::string warBuf;
			warBuf = std::format("{} +{}!", game->m_game_msg_list[21], war_contribution - game->m_player->m_war_contribution);
			hb::client::set_top_msg(game, warBuf.c_str(), 5);
		}
		else if (war_contribution < game->m_player->m_war_contribution)
		{
		}
		game->m_player->m_war_contribution = war_contribution;

		txt = std::format(NOTIFYMSG_ENEMYKILL_REWARD1, name);
		event_list_manager::get().add_event(txt.c_str(), 10);

		if (game->m_player->m_enemy_kill_count != enemy_kill_count)
		{
			if (game->m_player->m_enemy_kill_count > enemy_kill_count)
			{
				txt = std::format(NOTIFYMSG_ENEMYKILL_REWARD5, game->m_player->m_enemy_kill_count - enemy_kill_count);
				event_list_manager::get().add_event(txt.c_str(), 10);
			}
			else
			{
				txt = std::format(NOTIFYMSG_ENEMYKILL_REWARD6, enemy_kill_count - game->m_player->m_enemy_kill_count);
				event_list_manager::get().add_event(txt.c_str(), 10);
			}
		}

		game->m_player->m_exp = exp;
		game->m_player->m_enemy_kill_count = enemy_kill_count;
		audio_manager::get().play_game_sound(sound_type::effect, 23, 0);

		game->get_floating_text().remove_by_object_id(game->m_player->m_player_object_id);
		game->get_floating_text().add_notify_text(notify_text_type::enemy_kill, "Enemy Kill!", game->m_cur_time,
			game->m_player->m_player_object_id, game->m_map_data.get());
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

