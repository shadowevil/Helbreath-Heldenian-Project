#include "config_sync.h"
#include "game.h"
#include "fixed_text.h"
#include "screen_on_game.h"
#include "game_mode_manager.h"
#include "event_list_manager.h"
#include "chat_manager.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include "localization.h"
#include "audio_manager.h"
#include "dialog_box_city_hall_menu.h"
#include "dialog_box_ids.h"
#include "local_cache_manager.h"
#include "overlay_log_res_msg.h"
#include "net_messages.h"
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <string_view>
#include <cmath>
#include <format>
#include <string>

using namespace hb::shared::net;

namespace NetworkMessageHandlers {
	void HandleHunger(CGame* game, char* data, uint32_t msg_size)
	{
		char h_lv;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyHunger>(data, msg_size);
		if (!pkt) return;
		game->m_player->m_hunger_status = pkt->hunger;

		h_lv = game->m_player->m_hunger_status;
		if ((h_lv <= 40) && (h_lv > 30)) event_list_manager::get().add_event(hb::client::tr("notice.hunger.onset"), 10);
		if ((h_lv <= 25) && (h_lv > 20)) event_list_manager::get().add_event(hb::client::tr("notice.hunger.hungry"), 10);
		if ((h_lv <= 20) && (h_lv > 15)) event_list_manager::get().add_event(hb::client::tr("notice.hunger.very_hungry"), 10);
		if ((h_lv <= 15) && (h_lv > 10)) event_list_manager::get().add_event(hb::client::tr("notice.hunger.starving"), 10);
		if ((h_lv <= 10) && (h_lv >= 0)) event_list_manager::get().add_event(hb::client::tr("notice.hunger.critical"), 10);
	}

	void HandlePlayerNotOnGame(CGame* game, char* data, uint32_t msg_size)
	{
		std::string txt;
		// The not-on-game reply is the 28-byte PlayerNotOnGame and carries only the name (HH-0211).
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyPlayerNotOnGame>(data, msg_size);
		if (!pkt) return;
		const std::string_view name = hb::client::read_fixed_text(pkt->name);
		txt = std::format(NOTIFYMSG_PLAYER_STATUS3, name);
		event_list_manager::get().add_event(txt.c_str(), 10);
	}

	void HandleWhisperMode(CGame* game, bool active, char* data, uint32_t msg_size)
	{
		std::string txt;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyWhisperMode>(data, msg_size);
		if (!pkt) return;
		const std::string_view name = hb::client::read_fixed_text(pkt->name);
		if (active == true)
		{
			txt = std::format(NOTIFYMSG_WHISPERMODE1, name);
			ChatManager::get().add_whisper_target(name);
		}
		else txt = NOTIFYMSG_WHISPERMODE2;

		event_list_manager::get().add_event(txt.c_str(), 10);
	}

	void HandlePlayerCharacterContents(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketResponsePlayerCharacterContents>(data, msg_size);
		if (!pkt) return;

		game->m_player->m_angelic_str = 0;
		game->m_player->m_angelic_dex = 0;
		game->m_player->m_angelic_int = 0;
		game->m_player->m_angelic_mag = 0;

		game->m_player->m_hp = pkt->hp;
		game->m_player->m_mp = pkt->mp;
		game->m_player->m_sp = pkt->sp;
		game->m_player->m_stats_initialized = true;
		game->m_player->m_ac = pkt->ac;
		game->m_player->m_thac0 = pkt->thac0;
		game->m_player->m_level = pkt->level;
		game->m_player->m_str = pkt->str;
		game->m_player->m_int = pkt->intel;
		game->m_player->m_vit = pkt->vit;
		game->m_player->m_dex = pkt->dex;
		game->m_player->m_mag = pkt->mag;
		game->m_player->m_charisma = pkt->chr;
		game->m_player->m_lu_point = pkt->lu_point;
		game->m_player->m_exp = pkt->exp;
		game->m_player->m_enemy_kill_count = pkt->enemy_kills;
		game->m_player->m_pk_count = pkt->pk_count;
		game->m_player->m_reward_gold = pkt->reward_gold;

		game->m_location = hb::client::read_fixed_text(pkt->location);
		if (game->m_location.starts_with("aresden"))
		{
			game->m_player->m_aresden = true;
			game->m_player->m_citizen = true;
			game->m_player->m_hunter = false;
		}
		else if (game->m_location.starts_with("arehunter"))
		{
			game->m_player->m_aresden = true;
			game->m_player->m_citizen = true;
			game->m_player->m_hunter = true;
		}
		else if (game->m_location.starts_with("elvine"))
		{
			game->m_player->m_aresden = false;
			game->m_player->m_citizen = true;
			game->m_player->m_hunter = false;
		}
		else if (game->m_location.starts_with("elvhunter"))
		{
			game->m_player->m_aresden = false;
			game->m_player->m_citizen = true;
			game->m_player->m_hunter = true;
		}
		else
		{
			game->m_player->m_aresden = true;
			game->m_player->m_citizen = false;
			game->m_player->m_hunter = true;
		}

		game->m_player->m_super_attack_left = pkt->super_attack_left;
		game->m_max_stats = pkt->max_stats;
		game->m_max_level = pkt->max_level;
		game->m_max_bank_items = pkt->max_bank_items;
	}

	void HandleServerConfigUpdate(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketServerConfigUpdate>(data, msg_size);
		if (!pkt) return;

		game->m_max_stats = pkt->max_stats;
		game->m_max_level = pkt->max_level;
		game->m_max_bank_items = pkt->max_bank_items;
		game->m_base_stat_value = pkt->base_stat_value;
		game->m_max_creation_stat_value = pkt->max_creation_stat_value;
		game->m_creation_stat_points = pkt->creation_stat_points;

		// During login (no player yet), only store config values
		if (!game->m_player) return;

		hb::client::set_top_msg(game, "Server configuration has been updated.", 5);

		// Clamp any pending level-up allocations that would exceed the new max
		auto& p = *game->m_player;
		struct { int base; int16_t& pending; } stat_pairs[] = {
			{ p.m_str, p.m_lu_str }, { p.m_vit, p.m_lu_vit },
			{ p.m_dex, p.m_lu_dex }, { p.m_int, p.m_lu_int },
			{ p.m_mag, p.m_lu_mag }, { p.m_charisma, p.m_lu_char }
		};
		for (auto& [base, pending] : stat_pairs)
		{
			int overflow = (base + pending) - game->m_max_stats;
			if (overflow > 0 && pending > 0)
			{
				int16_t reduce = static_cast<int16_t>(std::min(static_cast<int>(pending), overflow));
				pending -= reduce;
				p.m_lu_point += reduce;
			}
		}
	}

	void init_player_response_handler(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, msg_size);
		if (!header) return;
		switch (header->msg_type) {
		case MsgType::Confirm:
		{
			hb::net::PacketRequestInitDataHashes req{};
			req.header.msg_id = MsgId::RequestInitData;
			const LocalCacheManager& cache = LocalCacheManager::get();
			hb::client::write_fixed_text(req.item_config_hash, cache.get_hash(ConfigCacheType::Items));
			hb::client::write_fixed_text(req.magic_config_hash, cache.get_hash(ConfigCacheType::Magic));
			hb::client::write_fixed_text(req.skill_config_hash, cache.get_hash(ConfigCacheType::Skills));
			hb::client::write_fixed_text(req.npc_config_hash, cache.get_hash(ConfigCacheType::Npcs));
			hb::client::write_fixed_text(req.map_config_hash, cache.get_hash(ConfigCacheType::Maps));
			hb::client::write_fixed_text(req.balance_config_hash, cache.get_hash(ConfigCacheType::BalanceConfig));
			hb::client::write_fixed_text(req.color_palette_config_hash, cache.get_hash(ConfigCacheType::ColorPalette));
			hb::client::write_fixed_text(req.attribute_type_config_hash, cache.get_hash(ConfigCacheType::AttributeTypes));
			hb::client::write_fixed_text(req.recipe_config_hash, cache.get_hash(ConfigCacheType::Recipes));
			hb::client::write_fixed_text(req.localization_config_hash, cache.get_hash(ConfigCacheType::Localization));
			game->send_game_packet(req);
			hb::client::begin_config_wait(game);
			hb::client::change_game_mode(game, GameMode::WaitingInitData);
		}
			break;

		case MsgType::Reject:
			show_log_result(game, hb::client::login_return::select_character, hb::client::login_message::world_server_full);
			break;
		}
	}

	void civil_right_admission_handler(CGame* game, char* data, uint32_t msg_size)
	{
		uint16_t result;
		const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, msg_size);
		if (!header) return;
		result = header->msg_type;

		switch (result) {
		case 0:
			game->get_dialog_box_manager().get_dialog_as<DialogBox_CityHallMenu>(DialogBoxId::CityHallMenu)->m_mode = DialogBox_CityHallMenu::mode::citizenship_failed;
			break;

		case 1:
			game->get_dialog_box_manager().get_dialog_as<DialogBox_CityHallMenu>(DialogBoxId::CityHallMenu)->m_mode = DialogBox_CityHallMenu::mode::citizenship_success;
			const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseCivilRight>(data, msg_size);
			if (!pkt) return;
			game->m_location = hb::client::read_fixed_text(pkt->location).substr(0, 10);
			if (game->m_location.starts_with("aresden"))
			{
				game->m_player->m_aresden = true;
				game->m_player->m_citizen = true;
				game->m_player->m_hunter = false;
			}
			else if (game->m_location.starts_with("arehunter"))
			{
				game->m_player->m_aresden = true;
				game->m_player->m_citizen = true;
				game->m_player->m_hunter = true;
			}
			else if (game->m_location.starts_with("elvine"))
			{
				game->m_player->m_aresden = false;
				game->m_player->m_citizen = true;
				game->m_player->m_hunter = false;
			}
			else if (game->m_location.starts_with("elvhunter"))
			{
				game->m_player->m_aresden = false;
				game->m_player->m_citizen = true;
				game->m_player->m_hunter = true;
			}
			else
			{
				game->m_player->m_aresden = true;
				game->m_player->m_citizen = false;
				game->m_player->m_hunter = true;
			}
			break;
		}
	}
}
