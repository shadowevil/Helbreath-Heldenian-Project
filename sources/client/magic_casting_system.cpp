#include "magic_casting_system.h"
#include "game.h"
#include "client_items.h"
#include "client_magic.h"
#include "magic.h"
#include "net_constants.h"
#include "event_list_manager.h"
#include "local_cache_manager.h"
#include "config_sync.h"
#include "inventory_manager.h"
#include "packet_send_helpers.h"
#include "game_mode_manager.h"
#include "input.h"
#include "item_name_formatter.h"
#include "packet/shared_packets.h"

#include "lan_eng.h"
#include "localization.h"
#include "screen_on_game.h"
#include "server_text.h"
#include "spectate_view.h"
#include "hotkey_bindings.h"
#include <cstdint>
#include <format>
#include <string>

using namespace hb::shared::net;
using namespace hb::shared::action;

magic_casting_system& magic_casting_system::get()
{
	static magic_casting_system instance;
	return instance;
}

void magic_casting_system::set_game(CGame* game)
{
	m_game = game;
}

void magic_casting_system::reset_session()
{
	m_game->m_casting_magic_type = -1;
}

int magic_casting_system::get_mana_cost(int magic_no)
{
	if (!m_game) return 1;
	int i, mana_save, mana_cost;
	mana_save = 0;
	if (magic_no < 0 || magic_no >= 100) return 1;
	if (!m_game->m_magic_cfg_list[magic_no]) return 1;
	for (i = 0; i < hb::shared::limits::MaxItems; i++)
	{
		if (m_game->m_player->m_item_list[i] == 0) continue;
		if (m_game->m_is_item_equipped[i] == true)
		{
			// Look up the item config — inventory items don't carry effect data
			CItem* cfg = hb::client::get_item_config(m_game, m_game->m_player->m_item_list[i]->m_id_num);
			if (!cfg) continue;

			auto effectType = cfg->get_item_effect_type();
			switch (effectType)
			{
			case hb::shared::item::ItemEffectType::AttackManaSave:
				mana_save += cfg->m_item_effect_value4;
				break;

			case hb::shared::item::ItemEffectType::add_effect:
				if (cfg->m_item_effect_value1 == hb::shared::item::to_int(hb::shared::item::AddEffectType::ManaSave))
				{
					mana_save += cfg->m_item_effect_value2;
				}
				break;

			default:
				break;
			}
		}
	}
	// Mana save max = 80%
	if (mana_save > 80) mana_save = 80;
	mana_cost = m_game->m_magic_cfg_list[magic_no]->m_value_1;
	if (m_game->m_player->m_is_safe_attack_mode) mana_cost = mana_cost * 140 / 100;
	if (mana_save > 0)
	{
		double v1 = static_cast<double>(mana_save);
		double v2 = (double)(v1 / 100.0f);
		double v3 = static_cast<double>(mana_cost);
		v1 = v2 * v3;
		v2 = v3 - v1;
		mana_cost = static_cast<int>(v2);
	}
	if (mana_cost < 1) mana_cost = 1;
	return mana_cost;
}

void magic_casting_system::begin_cast(int magic_no)
{
	if (!m_game) return;
	// A spectating GM casts nothing, not even the local targeting (HH-0679)
	if (hb::client::spectate::is_active()) return;
	if (!hb::client::ensure_config_loaded(m_game, ConfigCacheType::Magic)) return;
	if (magic_no < 0 || magic_no >= 100) return;
	if ((m_game->m_player->m_magic_mastery[magic_no] == 0) || (m_game->m_magic_cfg_list[magic_no] == 0)) return;

	// INT requirement check — covers hotkey/shortcut paths that bypass the dialog click handler
	int int_req = m_game->m_magic_cfg_list[magic_no]->m_value_2;
	int player_int = m_game->m_player->m_int + m_game->m_player->m_angelic_int;
	if (int_req > player_int)
	{
		event_list_manager::get().add_event(hb::client::tr("ui.magic.insufficient_intelligence"), 10);
		return;
	}

	if (m_game->m_player->m_hp <= 0) return;
	if (m_game->on_game()->m_is_get_pointing_mode == true) return;
	if (get_mana_cost(magic_no) > m_game->m_player->m_mp) return;
	if (inventory_manager::get().is_item_on_hand() == true)
	{
		event_list_manager::get().add_event(hb::client::tr("notice.magic.hands_occupied"), 10);
		return;
	}
	if (m_game->on_game()->m_skill_using_status == true)
	{
		event_list_manager::get().add_event(hb::client::tr("notice.magic.skill_active"), 10);
		return;
	}
	if (!m_game->m_player->m_playerAppearance.is_walking)
		m_game->send_game_packet(hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(CommonType::ToggleCombatMode));
	m_game->m_player->m_Controller.set_command(Type::Magic);
	m_game->m_casting_magic_type = magic_no;
	m_game->m_magic_short_cut = magic_no;
	m_game->m_recent_short_cut = magic_no + 100;
	m_game->on_game()->m_point_command_type = magic_no + 100;
	m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Magic);
}

namespace hb::client
{
	void send_cast_magic(CGame* game, int16_t target_x, int16_t target_y, int16_t magic_type, uint16_t target_object_id)
	{
		// sent unencrypted, as the release was before it had its own layout
		game->send_game_packet(hb::net::make_cast_magic(target_x, target_y, magic_type, target_object_id), false);
	}

	/// <summary>The key bound to shortcut num (F2 or F3 by default) as the player reads it; with assign, the Ctrl
	/// combination that sets it. Read from the binding table, so a rebound shortcut is named by its own key.</summary>
	/// <tags>hotkey, shortcut, key name</tags>
	static std::string shortcut_key_text(int num, bool assign)
	{
		key_combo combo = hotkey_bindings::get().combo((num == 3) ? hotkey_action::shortcut_f3 : hotkey_action::shortcut_f2);
		if (assign && !combo.empty()) combo.ctrl = true;
		return combo_text(combo);
	}

	void use_shortcut(CGame* game, int num)
	{
		std::string G_cTxt;
		if (GameModeManager::get_mode() != GameMode::MainGame) return;
		const std::string key_text = shortcut_key_text(num, false);
		const std::string assign_text = shortcut_key_text(num, true);
		if (hb::shared::input::is_ctrl_down() == true)
		{
			if (game->m_recent_short_cut == -1)
			{
				event_list_manager::get().add_event(hb::client::tr("notice.magic.hotkey_unassigned"), 10);
				G_cTxt = hb::client::tr("notice.hotkey.equip_item_or_magic", {{"function_key", key_text}});
				event_list_manager::get().add_event(G_cTxt.c_str(), 10);
				G_cTxt = hb::client::tr("notice.hotkey.cast_magic_first", {{"assign_key", assign_text}});
				event_list_manager::get().add_event(G_cTxt.c_str(), 10);
			}
			else
			{
				game->m_short_cut[num] = game->m_recent_short_cut;
				if (game->m_short_cut[num] < 100)
				{
					const int item_index = game->m_short_cut[num];
					if ((item_index < 0) || (item_index >= hb::shared::limits::MaxItems) || (game->m_player->m_item_list[item_index] == 0))
					{
						game->m_short_cut[num] = -1;
						game->m_recent_short_cut = -1;
						return;
					}

					auto itemInfo2 = item_name_formatter::get().format(game->m_player->m_item_list[item_index].get());
					auto effect2 = itemInfo2.effect_text();
					auto extra2 = itemInfo2.extra_text();
					G_cTxt = hb::client::tr("notice.hotkey.item_assigned",
						{{"item_name", std::format("{}", itemInfo2.name.c_str())},
						 {"item_effect", std::format("{}", effect2.c_str())},
						 {"item_details", std::format("{}", extra2.c_str())},
						 {"function_key", key_text}});
					event_list_manager::get().add_event(G_cTxt.c_str(), 10);
				}
				else if (game->m_short_cut[num] >= 100)
				{
					const CMagic* magic = hb::client::magic_config(game, game->m_short_cut[num] - 100);
					if (magic == nullptr)
					{
						game->m_short_cut[num] = -1;
						game->m_recent_short_cut = -1;
						return;
					}
					G_cTxt = hb::client::tr("notice.hotkey.magic_assigned",
						{{"spell_name", hb::client::server_text::text(magic->m_name_key)},
						 {"function_key", key_text}});
					event_list_manager::get().add_event(G_cTxt.c_str(), 10);
				}
			}
		}
		else
		{
			if (game->m_short_cut[num] == -1)
			{
				event_list_manager::get().add_event(hb::client::tr("notice.magic.hotkey_unassigned"), 10);
				G_cTxt = hb::client::tr("notice.hotkey.equip_item_or_magic", {{"function_key", key_text}});
				event_list_manager::get().add_event(G_cTxt.c_str(), 10);
				G_cTxt = hb::client::tr("notice.hotkey.cast_magic_first", {{"assign_key", assign_text}});
				event_list_manager::get().add_event(G_cTxt.c_str(), 10);
			}
			else if (game->m_short_cut[num] < 100)
			{
				inventory_manager::get().equip_item(static_cast<char>(game->m_short_cut[num]));
			}
			else if (game->m_short_cut[num] >= 100) magic_casting_system::get().begin_cast(game->m_short_cut[num] - 100);
		}
	}
}
