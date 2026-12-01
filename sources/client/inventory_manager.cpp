#include "inventory_manager.h"
#include "game.h"
#include "client_items.h"
#include "event_list_manager.h"
#include "teleport_manager.h"
#include "item_name_formatter.h"
#include "lan_eng.h"
#include "net_messages.h"
#include "packet_send_helpers.h"

#include <algorithm>
#include <climits>
#include <format>
#include "screen_on_game.h"
#include "audio_manager.h"
#include "balance_constants.h"
#include "dialog_box_exchange.h"
#include "dialog_box_item_drop.h"
#include "dialog_box_item_drop_amount.h"
#include "dialog_box_npc_action_query.h"
#include "dialog_box_sell_list.h"
#include "dialog_box_sell_or_repair.h"

using namespace hb::shared::net;
using hb::shared::item::EquipPos;
using hb::shared::item::to_int;

inventory_manager& inventory_manager::get()
{
	static inventory_manager instance;
	return instance;
}

void inventory_manager::set_game(CGame* game)
{
	m_game = game;
}

void inventory_manager::set_item_order(int where, int item_id)
{
	if (item_id < 0 || item_id >= hb::shared::limits::MaxItems) return;
	int i;

	switch (where) {
	case 0:
		for (i = 0; i < hb::shared::limits::MaxItems; i++)
			if (m_game->m_item_order[i] == item_id)
				m_game->m_item_order[i] = -1;

		for (i = 1; i < hb::shared::limits::MaxItems; i++)
			if ((m_game->m_item_order[i - 1] == -1) && (m_game->m_item_order[i] != -1)) {
				m_game->m_item_order[i - 1] = m_game->m_item_order[i];
				m_game->m_item_order[i] = -1;
			}

		for (i = 0; i < hb::shared::limits::MaxItems; i++)
			if (m_game->m_item_order[i] == -1) {
				m_game->m_item_order[i] = item_id;
				return;
			}
		break;
	}
}

int inventory_manager::calc_total_weight()
{
	int64_t weight = 0;
	for (int i = 0; i < hb::shared::limits::MaxItems; i++)
	{
		if (m_game->m_player->m_item_list[i] == nullptr) continue;
		CItem* item = m_game->m_player->m_item_list[i].get();
		CItem* cfg = hb::client::get_item_config(m_game, item->m_id_num);
		if (!cfg) continue;

		int lp = item->get_light_percent();
		int eff_w = (lp > 0) ? cfg->m_weight * (100 - lp) / 100 : cfg->m_weight;
		weight += CItem::calc_item_stack_weight(eff_w, static_cast<int>(item->m_instance.count));
	}
	return static_cast<int>(std::min<int64_t>(weight, INT_MAX));
}

int inventory_manager::get_total_item_count()
{
	int i, cnt;
	cnt = 0;
	for (i = 0; i < hb::shared::limits::MaxItems; i++)
		if (m_game->m_player->m_item_list[i] != 0) cnt++;
	return cnt;
}

int inventory_manager::get_bank_item_count()
{
	int i, cnt;

	cnt = 0;
	for (i = 0; i < hb::shared::limits::MaxBankItems; i++)
		if (m_game->m_player->m_bank_list[i] != 0) cnt++;

	return cnt;
}

void inventory_manager::erase_item(int item_id)
{
	if (item_id < 0 || item_id >= hb::shared::limits::MaxItems) return;
	int i;
	for (i = 0; i < 6; i++)
	{
		if (m_game->m_short_cut[i] == item_id)
		{
			std::string G_cTxt;
			auto itemInfo = item_name_formatter::get().format(m_game->m_player->m_item_list[item_id].get());
			auto effect = itemInfo.effect_text();
			auto extra = itemInfo.extra_text();
			if (i < 3) G_cTxt = std::format(ERASE_ITEM, itemInfo.name.c_str(), effect.c_str(), extra.c_str(), i + 1);
			else G_cTxt = std::format(ERASE_ITEM, itemInfo.name.c_str(), effect.c_str(), extra.c_str(), i + 7);
			event_list_manager::get().add_event(G_cTxt.c_str(), 10);
			m_game->m_short_cut[i] = -1;
		}
	}

	if (item_id == m_game->m_recent_short_cut)
		m_game->m_recent_short_cut = -1;
	for (i = 0; i < hb::shared::limits::MaxItems; i++)
		if (m_game->m_item_order[i] == item_id)
			m_game->m_item_order[i] = -1;
	for (i = 1; i < hb::shared::limits::MaxItems; i++)
		if ((m_game->m_item_order[i - 1] == -1) && (m_game->m_item_order[i] != -1))
		{
			m_game->m_item_order[i - 1] = m_game->m_item_order[i];
			m_game->m_item_order[i] = -1;
		}
	m_game->m_player->m_item_list[item_id].reset();
	slot_changed(item_id);
	m_game->m_is_item_equipped[item_id] = false;
	m_awaiting_reply[item_id] = false;
}

bool inventory_manager::check_item_operation_enabled(int item_id)
{
	if (item_id < 0 || item_id >= hb::shared::limits::MaxItems) return false;
	if (m_game->m_player->m_item_list[item_id] == 0) return false;
	if (m_game->m_player->m_Controller.get_command() < 0) return false;
	if (teleport_manager::get().is_requested()) return false;
	if (warn_if_locked(item_id)) return false;

	if ((m_game->m_player->m_item_list[item_id]->m_id_num == 867) && (m_game->on_game()->m_using_slate == true)) // Ancient Tablet
	{
		if ((m_game->m_map_index == 35) || (m_game->m_map_index == 36) || (m_game->m_map_index == 37))
		{
			event_list_manager::get().add_event(DEF_MSG_NOTIFY_SLATE_WRONG_MAP, 10);
			return false;
		}
		event_list_manager::get().add_event(DEF_MSG_NOTIFY_SLATE_ALREADYUSING, 10);
		return false;
	}

	if (m_game->get_dialog_box_manager().is_blocking_operation_active())
	{
		event_list_manager::get().add_event(BCHECK_ITEM_OPERATION_ENABLE1, 10);
		return false;
	}

	return true;
}

void inventory_manager::unequip_slot(int equip_pos)
{
	if (equip_pos < 0 || equip_pos >= hb::shared::item::DEF_MAXITEMEQUIPPOS) return;
	std::string G_cTxt;
	if (m_game->m_item_equipment_status[equip_pos] < 0) return;
	// Remove Angelic Stats
	CItem* cfg_eq = hb::client::get_item_config(m_game, m_game->m_player->m_item_list[m_game->m_item_equipment_status[equip_pos]]->m_id_num);
	if ((equip_pos >= 11)
		&& (cfg_eq && cfg_eq->get_item_type() == hb::shared::item::item_type::equipment))
	{
		short item_id = m_game->m_item_equipment_status[equip_pos];
		if (m_game->m_player->m_item_list[item_id]->m_id_num == hb::shared::item::ItemId::AngelicPendantSTR)
			m_game->m_player->m_angelic_str = 0;
		else if (m_game->m_player->m_item_list[item_id]->m_id_num == hb::shared::item::ItemId::AngelicPendantDEX)
			m_game->m_player->m_angelic_dex = 0;
		else if (m_game->m_player->m_item_list[item_id]->m_id_num == hb::shared::item::ItemId::AngelicPendantINT)
			m_game->m_player->m_angelic_int = 0;
		else if (m_game->m_player->m_item_list[item_id]->m_id_num == hb::shared::item::ItemId::AngelicPendantMAG)
			m_game->m_player->m_angelic_mag = 0;
	}

	auto itemInfo2 = item_name_formatter::get().format(m_game->m_player->m_item_list[m_game->m_item_equipment_status[equip_pos]].get());
	G_cTxt = std::format(ITEM_EQUIPMENT_RELEASED, itemInfo2.name.c_str());
	event_list_manager::get().add_event(G_cTxt.c_str(), 10);
	m_game->m_is_item_equipped[m_game->m_item_equipment_status[equip_pos]] = false;
	m_game->m_item_equipment_status[equip_pos] = -1;
}

void inventory_manager::equip_item(int item_id)
{
	if (item_id < 0 || item_id >= hb::shared::limits::MaxItems) return;
	std::string G_cTxt;
	if (check_item_operation_enabled(item_id) == false) return;
	if (m_game->m_is_item_equipped[item_id] == true) return;
	CItem* cfg = hb::client::get_item_config(m_game, m_game->m_player->m_item_list[item_id]->m_id_num);
	if (!cfg) return;
	if (cfg->get_equip_pos() == EquipPos::None)
	{
		event_list_manager::get().add_event(BITEMDROP_CHARACTER3, 10);
		return;
	}
	if (m_game->m_player->m_item_list[item_id]->m_instance.cur_durability == 0)
	{
		event_list_manager::get().add_event(BITEMDROP_CHARACTER1, 10);
		return;
	}
	int light_pct = m_game->m_player->m_item_list[item_id]->get_light_percent();
	int equip_weight = (light_pct > 0) ? cfg->m_weight * (100 - light_pct) / 100 : cfg->m_weight;
	if (CItem::required_strength(equip_weight) > m_game->m_player->m_str + m_game->m_player->m_angelic_str)
	{
		event_list_manager::get().add_event(BITEMDROP_CHARACTER2, 10);
		return;
	}
	if (!(m_game->m_player->m_item_list[item_id]->m_instance.custom_made) && (cfg->m_level_requirement > m_game->m_player->m_level))
	{
		event_list_manager::get().add_event(BITEMDROP_CHARACTER4, 10);
		return;
	}
	if (m_game->on_game()->m_skill_using_status == true)
	{
		event_list_manager::get().add_event(BITEMDROP_CHARACTER5, 10);
		return;
	}
	if (cfg->m_gender_requirement != 0)
	{
		switch (m_game->m_player->m_player_type) {
		case 1:
		case 2:
		case 3:
			if (cfg->m_gender_requirement != 1)
			{
				event_list_manager::get().add_event(BITEMDROP_CHARACTER6, 10);
				return;
			}
			break;
		case 4:
		case 5:
		case 6:
			if (cfg->m_gender_requirement != 2)
			{
				event_list_manager::get().add_event(BITEMDROP_CHARACTER7, 10);
				return;
			}
			break;
		}
	}

	{
		auto pkt = hb::net::make_common_request<hb::net::PacketRequestItemIndex>(CommonType::equip_item);
		pkt.item_index = static_cast<uint8_t>(item_id);
		m_game->send_game_packet(pkt);
	}
	m_game->m_recent_short_cut = item_id;
	unequip_slot(cfg->m_equip_pos);
	switch (cfg->get_equip_pos()) {
	case EquipPos::Head:
	case EquipPos::Body:
	case EquipPos::Arms:
	case EquipPos::Leggings:
	case EquipPos::Boots:
	case EquipPos::Back:
		unequip_slot(to_int(EquipPos::FullBody));
		break;
	case EquipPos::FullBody:
		unequip_slot(to_int(EquipPos::Head));
		unequip_slot(to_int(EquipPos::Body));
		unequip_slot(to_int(EquipPos::Arms));
		unequip_slot(to_int(EquipPos::Leggings));
		unequip_slot(to_int(EquipPos::Boots));
		unequip_slot(to_int(EquipPos::Back));
		break;
	case EquipPos::LeftHand:
	case EquipPos::RightHand:
		unequip_slot(to_int(EquipPos::TwoHand));
		break;
	case EquipPos::TwoHand:
		unequip_slot(to_int(EquipPos::RightHand));
		unequip_slot(to_int(EquipPos::LeftHand));
		break;
	}

	m_game->m_item_equipment_status[cfg->m_equip_pos] = item_id;
	m_game->m_is_item_equipped[item_id] = true;

	// Add Angelic Stats
	if ((cfg->get_item_type() == hb::shared::item::item_type::equipment)
		&& (cfg->get_equip_pos() >= EquipPos::LeftFinger))
	{
		int angel_value = m_game->m_player->m_item_list[item_id]->m_instance.enchant_bonus;
		if (m_game->m_player->m_item_list[item_id]->m_id_num == hb::shared::item::ItemId::AngelicPendantSTR)
			m_game->m_player->m_angelic_str = 1 + angel_value;
		else if (m_game->m_player->m_item_list[item_id]->m_id_num == hb::shared::item::ItemId::AngelicPendantDEX)
			m_game->m_player->m_angelic_dex = 1 + angel_value;
		else if (m_game->m_player->m_item_list[item_id]->m_id_num == hb::shared::item::ItemId::AngelicPendantINT)
			m_game->m_player->m_angelic_int = 1 + angel_value;
		else if (m_game->m_player->m_item_list[item_id]->m_id_num == hb::shared::item::ItemId::AngelicPendantMAG)
			m_game->m_player->m_angelic_mag = 1 + angel_value;
	}

	auto itemInfo3 = item_name_formatter::get().format(m_game->m_player->m_item_list[item_id].get());
	G_cTxt = std::format(BITEMDROP_CHARACTER9, itemInfo3.name.c_str());
	event_list_manager::get().add_event(G_cTxt.c_str(), 10);
	{
		short id = m_game->m_player->m_item_list[item_id]->m_id_num;
		if (id == hb::shared::item::ItemId::AngelicPendantSTR || id == hb::shared::item::ItemId::AngelicPendantDEX ||
			id == hb::shared::item::ItemId::AngelicPendantINT || id == hb::shared::item::ItemId::AngelicPendantMAG)
			audio_manager::get().play_game_sound(sound_type::effect, 52, 0);
		else
			audio_manager::get().play_game_sound(sound_type::effect, 28, 0);
	}
}

void inventory_manager::lock_item(int slot)
{
	if (slot >= 0 && slot < hb::shared::limits::MaxItems)
		if (auto* item = m_game->m_player->m_item_list[slot].get())
			item->m_locked = true;
}

bool inventory_manager::try_lock_item(int slot)
{
	if (slot >= 0 && slot < hb::shared::limits::MaxItems)
		if (auto* item = m_game->m_player->m_item_list[slot].get())
			return item->try_lock();
	return false;
}

void inventory_manager::unlock_item(int slot)
{
	if (slot >= 0 && slot < hb::shared::limits::MaxItems && !m_awaiting_reply[slot])
		if (auto* item = m_game->m_player->m_item_list[slot].get())
			item->m_locked = false;
}

void inventory_manager::unlock_unless_held(int slot)
{
	if (!is_held_by_dialog(slot)) unlock_item(slot);
}

void inventory_manager::lock_for_reply(int slot)
{
	if (slot < 0 || slot >= hb::shared::limits::MaxItems || !m_game->m_player->m_item_list[slot] || m_game->m_player->m_hp <= 0) return;
	m_awaiting_reply[slot] = true;
	lock_item(slot);
}

bool inventory_manager::is_awaiting_reply(int slot) const
{
	return slot >= 0 && slot < hb::shared::limits::MaxItems && m_awaiting_reply[slot];
}

void inventory_manager::release_reply(int slot)
{
	if (slot < 0 || slot >= hb::shared::limits::MaxItems) return;
	m_awaiting_reply[slot] = false;
	unlock_unless_held(slot);
}

void inventory_manager::release_all_replies()
{
	for (int i = 0; i < hb::shared::limits::MaxItems; i++)
		if (m_awaiting_reply[i]) release_reply(i);
}

bool inventory_manager::is_held_by_dialog(int slot) const
{
	auto& dialogs = m_game->get_dialog_box_manager();

	const auto* amount = dialogs.get_dialog_as<DialogBox_ItemDropAmount>(DialogBoxId::ItemDropExternal);
	if (amount->is_enabled() && amount->m_item_index == slot) return true;

	const auto* drop = dialogs.get_dialog_as<DialogBox_ItemDrop>(DialogBoxId::ItemDropConfirm);
	if (drop->is_enabled() && drop->m_item_index == slot) return true;

	const auto* confirm = dialogs.get_dialog_as<DialogBox_SellOrRepair>(DialogBoxId::SellOrRepair);
	if (confirm->is_enabled() && confirm->m_item_index == slot) return true;

	using npc_mode = DialogBox_NpcActionQuery::mode;
	const auto* npc = dialogs.get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery);
	const bool about_item = npc->m_mode == npc_mode::give_to_player || npc->m_mode == npc_mode::sell_to_shop
		|| npc->m_mode == npc_mode::deposit_to_warehouse;
	if (npc->is_enabled() && about_item && npc->m_item_index == slot) return true;

	const auto* sell = dialogs.get_dialog_as<DialogBox_SellList>(DialogBoxId::SellList);
	for (int i = 0; sell->is_enabled() && i < game_limits::max_sell_list; i++)
		if (sell->get_entry(i).index == slot) return true;

	const auto* trade = dialogs.get_dialog_as<DialogBox_Exchange>(DialogBoxId::Exchange);
	for (int i = 0; trade->is_enabled() && i < 4; i++)
		if (trade->m_slots[i].v1 != -1 && trade->m_slots[i].inv_slot == slot) return true;
	return false;
}

bool inventory_manager::is_locked(int slot) const
{
	if (slot >= 0 && slot < hb::shared::limits::MaxItems)
		if (auto* item = m_game->m_player->m_item_list[slot].get())
			return item->m_locked;
	return false;
}

bool inventory_manager::warn_if_locked(int slot)
{
	if (!is_locked(slot)) return false;
	event_list_manager::get().add_event(NOTIFY_MSG_ITEM_LOCKED, 10);
	return true;
}

void inventory_manager::unlock_all()
{
	m_awaiting_reply.fill(false);
	for (int i = 0; i < hb::shared::limits::MaxItems; i++)
		if (auto* item = m_game->m_player->m_item_list[i].get())
			item->m_locked = false;
}

void inventory_manager::reset_session()
{
	std::fill(std::begin(m_game->m_item_order), std::end(m_game->m_item_order), static_cast<char>(-1));
	m_game->m_item_equipment_status.fill(-1);
	m_game->m_is_item_equipped.fill(false);
	m_awaiting_reply.fill(false);
}

bool inventory_manager::has_item_with_sub_type(hb::shared::item::item_sub_type::item_sub_type sub_type)
{
	for (int i = 0; i < hb::shared::limits::MaxItems; i++)
		if (m_game->m_player->m_item_list[i] != 0) {
			CItem* cfg = hb::client::get_item_config(m_game, m_game->m_player->m_item_list[i]->m_id_num);
			if (cfg && cfg->get_item_sub_type() == sub_type) return true;
		}

	return false;
}

bool inventory_manager::is_item_on_hand()
{
	int i;
	for (i = 0; i < hb::shared::limits::MaxItems; i++)
		if ((m_game->m_player->m_item_list[i] != 0) && (m_game->m_is_item_equipped[i] == true))
		{
			CItem* cfg = hb::client::get_item_config(m_game, m_game->m_player->m_item_list[i]->m_id_num);
			if (cfg && ((cfg->get_equip_pos() == EquipPos::LeftHand)
				|| (cfg->get_equip_pos() == EquipPos::TwoHand)))
				return true;
		}
	for (i = 0; i < hb::shared::limits::MaxItems; i++)
		if ((m_game->m_player->m_item_list[i] != 0) && (m_game->m_is_item_equipped[i] == true))
		{
			CItem* cfg = hb::client::get_item_config(m_game, m_game->m_player->m_item_list[i]->m_id_num);
			if (cfg && cfg->get_equip_pos() == EquipPos::RightHand)
			{
				// Wands don't count as "item on hand" for combat
				if (cfg->get_weapon_class() == hb::shared::item::weapon_class::wand) return false;
				else return true;
			}
		}
	return false;
}
