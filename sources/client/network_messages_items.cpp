#include "game.h"
#include "fixed_text.h"
#include "build_item_manager.h"
#include "client_items.h"
#include "event_list_manager.h"
#include "inventory_manager.h"
#include "item_name_formatter.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include "localization.h"
#include "log.h"
#include "dialog_box_ids.h"
#include "dialog_box_bank.h"
#include "dialog_box_inventory.h"
#include "dialog_box_item_upgrade.h"
#include "dialog_box_sell_or_repair.h"
#include "dialog_box_exchange.h"
#include <string_view>
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cmath>
#include <format>
#include <string>
#include <vector>
#include <cstdint>
#include <memory>
#include <utility>
#include "item_durability.h"
#include "item_sprite_metadata.h"
#include "screen_on_game.h"
#include "audio_manager.h"
#include "item/item_instance_data.h"

using namespace hb::shared::net;
using namespace hb::shared::item;

namespace NetworkMessageHandlers {
	/// <summary>Finds the first spot in the inventory area where the item's sprite overlaps no other pack item, scanning rows top to bottom and columns left to right.</summary>
	/// <tags>inventory, item, position, sprite bounds</tags>
	/// <remarks>The scan covers x 0..170 and y -10..95 in steps of 5, the range the inventory drop clamps to. Bounds come from the sprite at its shown place, as in the inventory hit test.</remarks>
	/// <returns>True and the position in x and y, or false when no spot is free or the sprite is unknown.</returns>
	bool find_free_inventory_spot(CGame* game, short item_id, short& x, short& y)
	{
		using namespace hb::shared::limits;
		constexpr int min_x = InventoryPosMinX, max_x = InventoryPosMaxX, min_y = InventoryPosMinY, max_y = InventoryPosMaxY, step = 5;
		constexpr int origin = 1000; // keeps the bounds valid (top != -1) whatever the sprite pivot

		auto bounds_of = [game](short id, hb::shared::sprite::BoundRect& out, hb::shared::sprite::SpriteRect& picture) -> bool
		{
			CItem* cfg = hb::client::get_item_config(game, id);
			if (cfg == nullptr) return false;
			auto draw = hb::client::get_item_draw(game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
			if (draw.sprite == nullptr) return false;
			draw.sprite->CalculateBounds(origin, origin, draw.frame);
			out = draw.sprite->GetBoundRect();
			picture = draw.sprite->GetFrameRect(draw.frame);
			return out.IsValid();
		};

		hb::shared::sprite::BoundRect fit{};
		hb::shared::sprite::SpriteRect fit_picture{};
		if (!bounds_of(item_id, fit, fit_picture)) return false;

		struct placed_rect { int left, top, right, bottom; };
		// Where the picture is shown for a stored position, which near the bag's edge is not at that position
		auto shown_rect = [](const hb::shared::sprite::BoundRect& r, const hb::shared::sprite::SpriteRect& picture, int px, int py)
		{
			const hb::client::kit_point place = DialogBox_Inventory::shown_place(px, py, picture);
			return placed_rect{ r.left + place.x, r.top + place.y, r.right + place.x, r.bottom + place.y };
		};
		std::vector<placed_rect> placed;
		for (int i = 0; i < hb::shared::limits::MaxItems; i++)
		{
			const CItem* item = game->m_player->m_item_list[i].get();
			if (item == nullptr || game->m_is_item_equipped[i]) continue;
			hb::shared::sprite::BoundRect r{};
			hb::shared::sprite::SpriteRect picture{};
			if (!bounds_of(item->m_id_num, r, picture)) continue;
			placed.push_back(shown_rect(r, picture, item->m_x, item->m_y));
		}

		for (int cy = min_y; cy <= max_y; cy += step)
		{
			for (int cx = min_x; cx <= max_x; cx += step)
			{
				const placed_rect spot = shown_rect(fit, fit_picture, cx, cy);
				const bool overlaps = std::any_of(placed.begin(), placed.end(), [&](const placed_rect& p)
				{
					return spot.left < p.right && spot.right > p.left && spot.top < p.bottom && spot.bottom > p.top;
				});
				if (!overlaps)
				{
					x = static_cast<short>(cx);
					y = static_cast<short>(cy);
					return true;
				}
			}
		}
		return false;
	}

	/// <summary>Places a received item in the first free pack slot at the first free inventory spot (40,30 when none fits), and asks the server to remember it.</summary>
	/// <tags>inventory, item, slot, protocol 5</tags>
	/// <remarks>Stackable items that join an existing slot never get here (merge_received_stack takes them), so no position is copied from a same-id item.</remarks>
	/// <returns>The slot, or -1 when the pack is full.</returns>
	static int place_received_item(CGame* game, const hb::net::PacketItemInstance& instance)
	{
		short nX = 40, nY = 30;
		find_free_inventory_spot(game, instance.item_id, nX, nY);

		for (int i = 0; i < hb::shared::limits::MaxItems; i++)
		{
			if (game->m_player->m_item_list[i] != 0) continue;

			game->m_player->m_item_list[i] = std::make_unique<CItem>();
			inventory_manager::get().slot_changed(i);
			game->m_player->m_item_list[i]->m_id_num = instance.item_id;
			game->m_player->m_item_list[i]->m_x = nX;
			game->m_player->m_item_list[i]->m_y = nY;
			apply_item_instance(*game->m_player->m_item_list[i], instance);

			hb::net::PacketRequestSetItemPos req{};
			req.header.msg_id = MsgId::RequestSetItemPos;
			req.header.msg_type = 0;
			req.dir = static_cast<uint8_t>(i);
			req.x = static_cast<int16_t>(nX);
			req.y = static_cast<int16_t>(nY);
			game->send_game_packet(req, false);

			game->m_is_item_equipped[i] = false;

			for (int j = 0; j < hb::shared::limits::MaxItems; j++)
			{
				if (game->m_item_order[j] == -1)
				{
					game->m_item_order[j] = i;
					break;
				}
			}
			return i;
		}
		return -1;
	}

	/// <summary>Adds a received stack to the pack slot that already holds the item, when the item is stackable.</summary>
	/// <tags>inventory, item, stack, protocol 5</tags>
	/// <returns>The slot that took the stack, or -1 when the item is not stackable or none holds it.</returns>
	static int merge_received_stack(CGame* game, const hb::net::PacketItemInstance& instance)
	{
		CItem* cfg = hb::client::get_item_config(game, instance.item_id);
		if (!cfg || !cfg->is_stackable()) return -1;
		for (int i = 0; i < hb::shared::limits::MaxItems; i++)
		{
			if ((game->m_player->m_item_list[i] != 0) && (game->m_player->m_item_list[i]->m_id_num == instance.item_id))
			{
				game->m_player->m_item_list[i]->m_instance.count += instance.count;
				return i;
			}
		}
		return -1;
	}

	void HandleItemPurchased(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyItemBought>(data, msg_size);
		if (!pkt) return;

		auto info = item_name_formatter::get().format(pkt->item.item_id, to_instance_data(pkt->item));
		const std::string txt = std::format(NOTIFYMSG_ITEMPURCHASED, info.name, static_cast<uint32_t>(pkt->cost));
		event_list_manager::get().add_event(txt.c_str(), 10);

		if (merge_received_stack(game, pkt->item) >= 0) return;
		place_received_item(game, pkt->item);
	}

	void HandleItemObtained(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyItemGained>(data, msg_size);
		if (!pkt) return;

		auto info = item_name_formatter::get().format(pkt->item.item_id, to_instance_data(pkt->item));
		const std::string txt = std::format(NOTIFYMSG_ITEMOBTAINED2, info.name);
		event_list_manager::get().add_event(txt.c_str(), 10);
		audio_manager::get().play_game_sound(sound_type::effect, 20, 0);

		game->m_map_data->set_item(game->m_player->m_player_x, game->m_player->m_player_y, 0, {}, false);

		const int merged = merge_received_stack(game, pkt->item);
		if (merged >= 0)
		{
			inventory_manager::get().unlock_unless_held(merged);
			return;
		}
		if (place_received_item(game, pkt->item) >= 0)
			build_item_manager::get().update_available_recipes();
	}

	void HandleItemObtainedBulk(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyItemsGained>(data, msg_size);
		if (!pkt) return;

		auto info = item_name_formatter::get().format(pkt->item.item_id, to_instance_data(pkt->item));
		const std::string txt = std::format(NOTIFYMSG_ITEMOBTAINED2, info.name);
		event_list_manager::get().add_event(txt.c_str(), 10);
		audio_manager::get().play_game_sound(sound_type::effect, 20, 0);

		// Each copy takes its own slot (no stack merge).
		CItem* cfg = hb::client::get_item_config(game, pkt->item.item_id);
		int created = 0;
		for (int n = 0; n < pkt->item_count; n++)
		{
			const int slot = place_received_item(game, pkt->item);
			if (slot < 0) break;
			if (cfg)
			{
				const hb::shared::item::item_numbers numbers = cfg->numbers(game->m_player->m_item_list[slot]->m_instance.made_plus());
				game->m_player->m_item_list[slot]->m_durability = numbers.durability;
				game->m_player->m_item_list[slot]->m_weight = numbers.weight;
			}
			created++;
		}

		if (created > 0)
			build_item_manager::get().update_available_recipes();
	}

	void HandleItemDurabilityEnd(CGame* game, char* data, uint32_t msg_size)
	{
		short item_index;
		std::string txt;

		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyItemSlot>(data, msg_size);
		if (!pkt) return;
		item_index = static_cast<short>(pkt->item_index);
		if (item_index < 0 || item_index >= hb::shared::limits::MaxItems) return;
		if (!game->m_player->m_item_list[item_index]) return;

		auto itemInfo = item_name_formatter::get().format(game->m_player->m_item_list[item_index].get());
		txt = std::format(NOTIFYMSG_ITEM_DURABILITY_END1, itemInfo.name.c_str());
		event_list_manager::get().add_event(txt.c_str(), 10);
		inventory_manager::get().clear_worn_position(item_index);
		game->m_is_item_equipped[item_index] = false;
		game->m_player->m_item_list[item_index]->m_instance.cur_durability = 0;

		audio_manager::get().play_game_sound(sound_type::effect, 10, 0);
	}

	void HandleItemReleased(CGame* game, char* data, uint32_t msg_size)
	{
		short item_index;
		std::string txt;

		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyItemSlot>(data, msg_size);
		if (!pkt) return;
		item_index = static_cast<short>(pkt->item_index);
		if (item_index < 0 || item_index >= hb::shared::limits::MaxItems) return;
		if (!game->m_player->m_item_list[item_index]) return;

		auto itemInfo2 = item_name_formatter::get().format(game->m_player->m_item_list[item_index].get());
		txt = std::format(ITEM_EQUIPMENT_RELEASED, itemInfo2.name.c_str());
		event_list_manager::get().add_event(txt.c_str(), 10);
		game->m_is_item_equipped[item_index] = false;
		inventory_manager::get().clear_worn_position(item_index);

		{
			short id = game->m_player->m_item_list[item_index]->m_id_num;
			if (id == hb::shared::item::ItemId::AngelicPendantSTR || id == hb::shared::item::ItemId::AngelicPendantDEX ||
				id == hb::shared::item::ItemId::AngelicPendantINT || id == hb::shared::item::ItemId::AngelicPendantMAG)
				audio_manager::get().play_game_sound(sound_type::effect, 53, 0);
			else
				audio_manager::get().play_game_sound(sound_type::effect, 29, 0);
		}
	}

	void HandleSetItemCount(CGame* game, char* data, uint32_t msg_size)
	{
		short  item_index;
		uint64_t count;
		bool   is_item_use_response;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifySetItemCount>(data, msg_size);
		if (!pkt) return;
		item_index = static_cast<short>(pkt->item_index);
		if (item_index < 0 || item_index >= hb::shared::limits::MaxItems) return;
		count = pkt->count;
		is_item_use_response = (pkt->notify != 0);
		if (pkt->notify == hb::net::item_count_reply::use_refused) game->on_game()->release_item_use();
		if (game->m_player->m_item_list[item_index] != 0)
		{
			game->m_player->m_item_list[item_index]->m_instance.count = count;
			if (is_item_use_response == true) inventory_manager::get().release_reply(item_index);
		}
	}

	void HandleItemDepleted_EraseItem(CGame* game, char* data, uint32_t msg_size)
	{
		short  item_index;
		bool   is_use_item_result;
		std::string txt;

		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyItemDepletedEraseItem>(data, msg_size);
		if (!pkt) return;
		item_index = static_cast<short>(pkt->item_index);
		if (item_index < 0 || item_index >= hb::shared::limits::MaxItems) return;
		if (!game->m_player->m_item_list[item_index]) return;
		is_use_item_result = (pkt->use_result != 0);

		auto itemInfo3 = item_name_formatter::get().format(game->m_player->m_item_list[item_index].get());

		CItem* cfg = hb::client::get_item_config(game, game->m_player->m_item_list[item_index]->m_id_num);

		if (game->m_is_item_equipped[item_index] == true) {
			txt = std::format(ITEM_EQUIPMENT_RELEASED, itemInfo3.name.c_str());
			event_list_manager::get().add_event(txt.c_str(), 10);

			game->m_is_item_equipped[item_index] = false;
		}

		if (cfg && (cfg->is_stackable())) {
			txt = std::format(NOTIFYMSG_ITEMDEPlETED_ERASEITEM2, itemInfo3.name.c_str());
		}
		else if (cfg) {
			auto eff = cfg->get_item_effect_type();
			if (eff == ItemEffectType::HP || eff == ItemEffectType::SP || eff == ItemEffectType::MP || eff == ItemEffectType::HPStock) {
				if (is_use_item_result == true) {
					txt = std::format(NOTIFYMSG_ITEMDEPlETED_ERASEITEM4, itemInfo3.name.c_str());
					if ((game->m_player->m_player_type >= 1) && (game->m_player->m_player_type <= 3))
						audio_manager::get().play_game_sound(sound_type::character, 19, 0);
					if ((game->m_player->m_player_type >= 4) && (game->m_player->m_player_type <= 6))
						audio_manager::get().play_game_sound(sound_type::character, 20, 0);
				}
			}
			else if (cfg->get_item_type() == item_type::consumable || cfg->get_item_sub_type() == item_sub_type::target) {
				if (is_use_item_result == true) {
					txt = std::format(NOTIFYMSG_ITEMDEPlETED_ERASEITEM3, itemInfo3.name.c_str());
				}
			}
			else {
				if (is_use_item_result == true) {
					txt = std::format(NOTIFYMSG_ITEMDEPlETED_ERASEITEM6, itemInfo3.name.c_str());
					audio_manager::get().play_game_sound(sound_type::effect, 10, 0);
				}
			}
		}
		if (!txt.empty()) event_list_manager::get().add_event(txt.c_str(), 10);

		if (is_use_item_result == true) game->on_game()->release_item_use();
		inventory_manager::get().erase_item(static_cast<char>(item_index));
		build_item_manager::get().update_available_recipes();
	}

	void HandleDropItemFin_EraseItem(CGame* game, char* data, uint32_t msg_size)
	{
		int amount;
		short  item_index;
		std::string txt;

		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyDropItemFinEraseItem>(data, msg_size);
		if (!pkt) return;
		item_index = static_cast<short>(pkt->item_index);
		if (item_index < 0 || item_index >= hb::shared::limits::MaxItems) return;
		if (!game->m_player->m_item_list[item_index]) return;
		amount = static_cast<int>(pkt->amount);

		auto itemInfo4 = item_name_formatter::get().format(game->m_player->m_item_list[item_index].get());

		if (game->m_is_item_equipped[item_index] == true)
		{
			txt = std::format(ITEM_EQUIPMENT_RELEASED, itemInfo4.name.c_str());
			event_list_manager::get().add_event(txt.c_str(), 10);
			game->m_is_item_equipped[item_index] = false;
		}
		if (game->m_player->m_hp > 0)
		{
			txt = std::format(NOTIFYMSG_THROW_ITEM2, itemInfo4.name.c_str());
		}
		else
		{
			if (amount < 2)
				txt = std::format(NOTIFYMSG_DROPITEMFIN_ERASEITEM3, itemInfo4.name.c_str());
			else
			{
				txt = std::format(NOTIFYMSG_DROPITEMFIN_ERASEITEM5, itemInfo4.name.c_str());
			}
		}
		event_list_manager::get().add_event(txt.c_str(), 10);
		inventory_manager::get().erase_item(static_cast<char>(item_index));
		build_item_manager::get().update_available_recipes();
	}

	void HandleGiveItemFin_EraseItem(CGame* game, char* data, uint32_t msg_size)
	{
		int amount;
		short  item_index;
		std::string txt;

		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyGiveItemFinEraseItem>(data, msg_size);
		if (!pkt) return;
		item_index = static_cast<short>(pkt->item_index);
		if (item_index < 0 || item_index >= hb::shared::limits::MaxItems) return;
		if (!game->m_player->m_item_list[item_index]) return;
		amount = static_cast<int>(pkt->amount);

		const std::string_view name = hb::client::read_fixed_text(pkt->name);

		const std::string item_name = item_name_formatter::get().format(game->m_player->m_item_list[item_index]->m_id_num, game->m_player->m_item_list[item_index]->m_instance.made_plus()).name;

		if (game->m_is_item_equipped[item_index] == true) {
			txt = std::format(ITEM_EQUIPMENT_RELEASED, item_name);
			event_list_manager::get().add_event(txt.c_str(), 10);

			game->m_is_item_equipped[item_index] = false;
		}
		if (name.empty()) txt = std::format(NOTIFYMSG_GIVEITEMFIN_ERASEITEM2, amount, item_name);
		else {
			if (name == "Howard")
				txt = std::format(NOTIFYMSG_GIVEITEMFIN_ERASEITEM3, amount, item_name);
			else if (name == "William")
				txt = std::format(NOTIFYMSG_GIVEITEMFIN_ERASEITEM4, amount, item_name);
			else if (name == "Kennedy")
				txt = std::format(NOTIFYMSG_GIVEITEMFIN_ERASEITEM5, amount, item_name);
			else if (name == "Tom")
				txt = std::format(NOTIFYMSG_GIVEITEMFIN_ERASEITEM7, amount, item_name);
			else txt = std::format(NOTIFYMSG_GIVEITEMFIN_ERASEITEM8, amount, item_name, name);
		}
		event_list_manager::get().add_event(txt.c_str(), 10);
		inventory_manager::get().erase_item(static_cast<char>(item_index));
		build_item_manager::get().update_available_recipes();
	}

	void HandleItemRepaired(CGame* game, char* data, uint32_t msg_size)
	{
		std::string txt;
		uint32_t item_id, life;

		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyItemRepaired>(data, msg_size);
		if (!pkt) return;
		item_id = pkt->item_id;
		if (item_id >= static_cast<uint32_t>(hb::shared::limits::MaxItems)) return;
		if (!game->m_player->m_item_list[item_id]) return;
		life = pkt->life;

		game->m_player->m_item_list[item_id]->m_instance.cur_durability = static_cast<uint16_t>(life);
		inventory_manager::get().release_reply(item_id);
		auto itemInfo5 = item_name_formatter::get().format(game->m_player->m_item_list[item_id].get());

		txt = std::format(NOTIFYMSG_ITEMREPAIRED1, itemInfo5.name.c_str());

		event_list_manager::get().add_event(txt.c_str(), 10);
		game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::SellOrRepair);
	}

	/// <summary>Opens the sell or repair confirm about the quoted slot. Null when one is already open (a later quote changes nothing of it) or the slot is empty.</summary>
	/// <tags>shop, sell, repair, quote</tags>
	static DialogBox_SellOrRepair* open_quote_confirm(CGame* game, int confirm_mode, int item_index, int cur_durability)
	{
		auto& dialogs = game->get_dialog_box_manager();
		if (dialogs.is_enabled(DialogBoxId::SellOrRepair)) return nullptr;
		dialogs.enable_dialog_box(DialogBoxId::SellOrRepair, confirm_mode, item_index, cur_durability);
		if (!dialogs.is_enabled(DialogBoxId::SellOrRepair)) return nullptr;
		return dialogs.get_dialog_as<DialogBox_SellOrRepair>(DialogBoxId::SellOrRepair);
	}

	void HandleRepairItemPrice(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyRepairQuote>(data, msg_size);
		if (!pkt) return;
		if (auto* confirm = open_quote_confirm(game, 2, pkt->item_index, pkt->cur_durability))
			confirm->m_secondary_price = pkt->price;
		inventory_manager::get().release_reply(pkt->item_index);
	}

	void HandleRepairAllPrices(CGame* game, char* data, uint32_t msg_size)
	{
		int i;

		const auto* header = hb::net::PacketCast<hb::net::PacketNotifyRepairAllPricesHeader>(data, msg_size);
		if (!header) return;
		const auto* entries = reinterpret_cast<const hb::net::PacketNotifyRepairAllPricesEntry*>(
			data + sizeof(hb::net::PacketNotifyRepairAllPricesHeader));
		// The listed entries follow the header: a list too short for them is ignored (HH-0211).
		const int total = std::clamp(static_cast<int>(header->total), 0, hb::shared::limits::MaxItems);
		if (msg_size < sizeof(hb::net::PacketNotifyRepairAllPricesHeader)
			+ static_cast<std::size_t>(total) * sizeof(hb::net::PacketNotifyRepairAllPricesEntry)) return;
		game->totalPrice = 0;
		game->totalItemRepair = total;

		for (i = 0; i < game->totalItemRepair; i++)
		{
			game->m_repair_all[i].index = entries[i].index;
			game->m_repair_all[i].price = entries[i].price;

			game->totalPrice += game->m_repair_all[i].price;
		}
		if (game->totalItemRepair == 0)
			game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::RepairAll, 1, 0, 0);
		else
			game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::RepairAll, 0, 0, 0);
	}

	void HandleSellItemPrice(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifySellQuote>(data, msg_size);
		if (!pkt) return;
		if (auto* confirm = open_quote_confirm(game, 1, pkt->item_index, pkt->cur_durability))
		{
			confirm->m_secondary_price = pkt->price;
			confirm->m_item_count = pkt->amount;
		}
		inventory_manager::get().release_reply(pkt->item_index);
	}

	void HandleCannotRepairItem(CGame* game, char* data, uint32_t msg_size)
	{
		std::string txt;


		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyItemRefused>(data, msg_size);
		if (!pkt) return;
		const auto v1 = pkt->item_index;
		const auto v2 = pkt->reason;
		if (v1 < 0 || v1 >= hb::shared::limits::MaxItems) return;
		if (!game->m_player->m_item_list[v1]) { inventory_manager::get().release_reply(v1); return; }
		auto itemInfo6 = item_name_formatter::get().format(game->m_player->m_item_list[v1].get());

		switch (v2) {
		case 1:
			txt = std::format(NOTIFYMSG_CANNOT_REPAIR_ITEM1, itemInfo6.name.c_str());
			event_list_manager::get().add_event(txt.c_str(), 10);
			break;
		case 2:
			txt = std::format(NOTIFYMSG_CANNOT_REPAIR_ITEM2, itemInfo6.name.c_str());
			event_list_manager::get().add_event(txt.c_str(), 10);
			break;
		}
		inventory_manager::get().release_reply(v1);
	}

	void HandleCannotSellItem(CGame* game, char* data, uint32_t msg_size)
	{
		std::string txt;


		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyItemRefused>(data, msg_size);
		if (!pkt) return;
		const auto v1 = pkt->item_index;
		const auto v2 = pkt->reason;
		if (v1 < 0 || v1 >= hb::shared::limits::MaxItems) return;
		if (!game->m_player->m_item_list[v1]) { inventory_manager::get().release_reply(v1); return; }

		auto itemInfo7 = item_name_formatter::get().format(game->m_player->m_item_list[v1].get());

		switch (v2) {
		case 1:
			txt = std::format(NOTIFYMSG_CANNOT_SELL_ITEM1, itemInfo7.name.c_str());
			event_list_manager::get().add_event(txt.c_str(), 10);
			break;

		case 2:
			txt = std::format(NOTIFYMSG_CANNOT_SELL_ITEM2, itemInfo7.name.c_str());
			event_list_manager::get().add_event(txt.c_str(), 10);
			break;

		case 3:
			txt = std::format(NOTIFYMSG_CANNOT_SELL_ITEM3, itemInfo7.name.c_str());
			event_list_manager::get().add_event(txt.c_str(), 10);
			event_list_manager::get().add_event(hb::client::tr("notice.item.sell.citizenship_required"), 10);
			break;

		case 4:
			event_list_manager::get().add_event(hb::client::tr("notice.item.sell.bag_full"), 10);
			event_list_manager::get().add_event(hb::client::tr("notice.item.sell.reduce_bag_weight"), 10);
			break;
		}
		inventory_manager::get().release_reply(v1);
	}

	void HandleCannotGiveItem(CGame* game, char* data, uint32_t msg_size)
	{
		std::string txt;

		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyGiveRefused>(data, msg_size);
		if (!pkt) return;
		const auto item_index = pkt->item_index;
		if (item_index >= hb::shared::limits::MaxItems) return;
		if (!game->m_player->m_item_list[item_index]) return;
		const std::string_view name = hb::client::read_fixed_text(pkt->name);

		auto itemInfo8 = item_name_formatter::get().format(game->m_player->m_item_list[item_index].get());
		txt = std::format(NOTIFYMSG_CANNOT_GIVE_ITEM2, itemInfo8.name.c_str(), name);

		event_list_manager::get().add_event(txt.c_str(), 10);
		inventory_manager::get().release_reply(item_index);
	}

	void HandleItemColorChange(CGame* game, char* data, uint32_t msg_size)
	{
		short item_index, item_color;
		std::string txt;

		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyItemColorChange>(data, msg_size);
		if (!pkt) return;
		item_index = static_cast<short>(pkt->item_index);
		if (item_index < 0 || item_index >= hb::shared::limits::MaxItems) return;
		item_color = static_cast<short>(pkt->item_color);

		if (game->m_player->m_item_list[item_index] != 0) {
			auto itemInfo9 = item_name_formatter::get().format(game->m_player->m_item_list[item_index].get());
			if (item_color != -1) {
				game->m_player->m_item_list[item_index]->m_instance.item_color = static_cast<uint8_t>(item_color);
				txt = std::format(NOTIFYMSG_ITEMCOLOR_CHANGE1, itemInfo9.name.c_str());
				event_list_manager::get().add_event(txt.c_str(), 10);
			}
			else {
				txt = std::format(NOTIFYMSG_ITEMCOLOR_CHANGE2, itemInfo9.name.c_str());
				event_list_manager::get().add_event(txt.c_str(), 10);
			}
		}
	}

	void HandleDropItemFin_CountChanged(CGame* game, char* data, uint32_t msg_size)
	{
		std::string txt;

		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyDropItemFinCountChanged>(data, msg_size);
		if (!pkt) return;
		const auto item_index = pkt->item_index;
		if (item_index < 0 || item_index >= hb::shared::limits::MaxItems) return;
		if (!game->m_player->m_item_list[item_index]) return;
		const auto amount = static_cast<int>(pkt->amount);

		txt = std::format(NOTIFYMSG_THROW_ITEM1, amount, item_name_formatter::get().format(game->m_player->m_item_list[item_index]->m_id_num, game->m_player->m_item_list[item_index]->m_instance.made_plus()).name);

		event_list_manager::get().add_event(txt.c_str(), 10);
	}

	void HandleGiveItemFin_CountChanged(CGame* game, char* data, uint32_t msg_size)
	{
		std::string txt;

		uint16_t item_index;
		int amount;

		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyGiveItemFinCountChanged>(data, msg_size);
		if (!pkt) return;
		item_index = pkt->item_index;
		if (item_index >= hb::shared::limits::MaxItems) return;
		if (!game->m_player->m_item_list[item_index]) return;
		amount = static_cast<int>(pkt->amount);

		const std::string_view name = hb::client::read_fixed_text(pkt->name);

		if (amount == 1) txt = std::format(NOTIFYMSG_GIVEITEMFIN_COUNTCHANGED1, item_name_formatter::get().format(game->m_player->m_item_list[item_index]->m_id_num, game->m_player->m_item_list[item_index]->m_instance.made_plus()).name, name);
		else txt = std::format(NOTIFYMSG_GIVEITEMFIN_COUNTCHANGED2, amount, item_name_formatter::get().format(game->m_player->m_item_list[item_index]->m_id_num, game->m_player->m_item_list[item_index]->m_instance.made_plus()).name, name);
		event_list_manager::get().add_event(txt.c_str(), 10);
	}

	/// <summary>Fills one exchange slot from an offer: the amount, colour, durability, the derived maximum and performance, the item and owner names, and the instance data.</summary>
	/// <tags>exchange, trade, slot, protocol 5</tags>
	/// <remarks>The max durability and the old "performance" (special_effect_value2 + 100) come from the client's item config and the instance, not the wire.</remarks>
	static void fill_exchange_slot(CGame* game, DialogBox_Exchange::ExchangeSlot& slot, const hb::net::PacketNotifyExchangeOffer& offer)
	{
		CItem* cfg = hb::client::get_item_config(game, offer.item.item_id);
		slot.item_data = to_instance_data(offer.item);
		slot.item_data.count = 0; // the dialog prints the offered amount itself, so the name must not carry the stack's
		slot.v1 = 0; // occupied marker (was sprite)
		slot.v2 = 0; // unused (was sprite_frame)
		slot.v3 = offer.amount;
		slot.item_color = offer.item.item_color;
		slot.v5 = static_cast<int>(offer.item.cur_durability);
		slot.v6 = cfg ? hb::client::max_durability(*cfg, slot.item_data, game->m_prefix_multiplier) : 0;
		slot.v7 = static_cast<int>(offer.item.special_effect_value2) + 100;
		slot.str1.assign(cfg ? cfg->m_name : "");
		slot.str2 = hb::client::read_fixed_text(offer.owner_name);
		slot.item_id = offer.item.item_id;
	}

	/// <summary>The server took the player's offer: shows it in the next free place, which holds the item's slot locked.</summary>
	/// <tags>exchange, trade, item lock</tags>
	/// <remarks>When the window has closed meanwhile, or is full, the slot is only released.</remarks>
	static void place_own_offer(CGame* game, DialogBox_Exchange& dialog, const hb::net::PacketNotifyExchangeOffer& offer)
	{
		const int place = dialog.find_empty_slot(0, 4);
		if (dialog.is_enabled() && place != -1)
		{
			dialog.m_slots[place].inv_slot = offer.item_index;
			inventory_manager::get().lock_item(offer.item_index);
			fill_exchange_slot(game, dialog.m_slots[place], offer);
		}
		inventory_manager::get().release_reply(offer.item_index);
	}

	void HandleSetExchangeItem(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyExchangeOffer>(data, msg_size);
		if (!pkt) return;

		auto* exDlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_Exchange>(DialogBoxId::Exchange);
		if (pkt->side == exchange_side::mine)
		{
			place_own_offer(game, *exDlg, *pkt);
			return;
		}
		const int place = exDlg->find_empty_slot(4, 8);
		if (place != -1) fill_exchange_slot(game, exDlg->m_slots[place], *pkt);
	}

	void HandleOpenExchangeWindow(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyExchangeOffer>(data, msg_size);
		if (!pkt) return;

		game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Exchange, 1, 0, 0);
		auto* exDlg = game->get_dialog_box_manager().get_dialog_as<DialogBox_Exchange>(DialogBoxId::Exchange);
		for (int j = 0; j < 8; j++)
		{
			exDlg->m_slots[j].v1 = -1;
			exDlg->m_slots[j].v2 = -1;
			exDlg->m_slots[j].v3 = -1;
			exDlg->m_slots[j].item_color = 0;
			exDlg->m_slots[j].v5 = -1;
			exDlg->m_slots[j].v6 = -1;
			exDlg->m_slots[j].v7 = -1;
			exDlg->m_slots[j].item_id = -1;
			exDlg->m_slots[j].inv_slot = -1;
			exDlg->m_slots[j].item_data.clear();
		}
		int i;
		if (pkt->side == exchange_side::mine)  // Set the item I want to exchange
		{
			i = 0;
			if (pkt->item_index < hb::shared::limits::MaxItems)
			{
				inventory_manager::get().lock_item(pkt->item_index);
				exDlg->m_slots[i].inv_slot = pkt->item_index;
			}
		}
		else // Set the item he proposes me.
		{
			i = 4;
		}
		fill_exchange_slot(game, exDlg->m_slots[i], *pkt);
		if (pkt->side == exchange_side::mine) inventory_manager::get().release_reply(pkt->item_index);
	}

	void HandleCurDurability(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyCurDurability>(data, msg_size);

		if (!pkt)
			return;

		int item_index = pkt->item_index;
		if (item_index < 0 || item_index >= hb::shared::limits::MaxItems) return;

		if (game->m_player->m_item_list[item_index] == nullptr)
			return;

		game->m_player->m_item_list[item_index]->m_instance.cur_durability = static_cast<uint16_t>(pkt->cur_durability);
	}

	void HandleNotEnoughGold(CGame* game, char* data, uint32_t msg_size)
	{
		game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::SellOrRepair);
		event_list_manager::get().add_event(hb::client::tr("notice.shop.insufficient_gold"), 10);
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyNotEnoughGold>(data, msg_size);
		if (!pkt) return;
		if (pkt->item_index >= 0 && pkt->item_index < hb::shared::limits::MaxItems) {
			inventory_manager::get().release_reply(pkt->item_index);
		}
	}

	void HandleCannotCarryMoreItem(CGame* game, char* data, uint32_t msg_size)
	{
		event_list_manager::get().add_event(hb::client::tr("notice.item.inventory_limit"), 10);
		event_list_manager::get().add_event(hb::client::tr("notice.item.bag_full"), 10);
		game->get_dialog_box_manager().get_dialog_as<DialogBox_Bank>(DialogBoxId::Bank)->m_mode = DialogBox_Bank::mode::list;
	}

	/// <summary>Sets the stat bonus of a worn angelic pendant from its level. Any other item changes nothing.</summary>
	/// <tags>angelic pendant, stats</tags>
	static void set_angelic_bonus(CGame* game, int item_index)
	{
		if (!game->m_is_item_equipped[item_index]) return;

		const CItem& item = *game->m_player->m_item_list[item_index];
		const int bonus = 1 + item.m_instance.stone_level();
		switch (item.m_id_num) {
		case hb::shared::item::ItemId::AngelicPendantSTR: game->m_player->m_angelic_str = bonus; break;
		case hb::shared::item::ItemId::AngelicPendantDEX: game->m_player->m_angelic_dex = bonus; break;
		case hb::shared::item::ItemId::AngelicPendantINT: game->m_player->m_angelic_int = bonus; break;
		case hb::shared::item::ItemId::AngelicPendantMAG: game->m_player->m_angelic_mag = bonus; break;
		}
	}

	void HandleItemAttributeChange(CGame* game, char* data, uint32_t msg_size)
	{
		short v1;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyItemAttributes>(data, msg_size);
		if (!pkt) return;
		v1 = static_cast<short>(pkt->item_index);
		if (v1 < 0 || v1 >= hb::shared::limits::MaxItems) return;
		if (!game->m_player->m_item_list[v1]) return;
		game->m_player->m_item_list[v1]->load_attributes_from(*pkt);
		game->m_player->m_item_list[v1]->m_instance.special_effect_value1 = pkt->special_effect_value1;
		game->m_player->m_item_list[v1]->m_instance.special_effect_value2 = pkt->special_effect_value2;
		set_angelic_bonus(game, v1);

		if (pkt->upgrade_result == item_upgrade_result::failed)
		{
			if (game->get_dialog_box_manager().is_enabled(DialogBoxId::ItemUpgrade) == true)
			{
				game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemUpgrade>(DialogBoxId::ItemUpgrade)->m_mode = DialogBox_ItemUpgrade::mode::failed;
			}
			audio_manager::get().play_game_sound(sound_type::effect, 24, 5);
		}
		else if (pkt->upgrade_result == item_upgrade_result::success)
		{
			if (game->get_dialog_box_manager().is_enabled(DialogBoxId::ItemUpgrade) == true)
			{
				game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemUpgrade>(DialogBoxId::ItemUpgrade)->m_mode = DialogBox_ItemUpgrade::mode::success;
			}
			audio_manager::get().play_game_sound(sound_type::effect, 23, 5);
			switch (game->m_player->m_player_type) {
			case 1:
			case 2:
			case 3:
				audio_manager::get().play_game_sound(sound_type::character, 21, 0);
				break;
			case 4:
			case 5:
			case 6:
				audio_manager::get().play_game_sound(sound_type::character, 22, 0);
				break;
			}
		}
	}

	void HandleItemUpgradeFail(CGame* game, char* data, uint32_t msg_size)
	{
		short v1;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyItemUpgradeFail>(data, msg_size);
		if (!pkt) return;
		v1 = static_cast<short>(pkt->reason);
		if (game->get_dialog_box_manager().is_enabled(DialogBoxId::ItemUpgrade) == false) return;
		audio_manager::get().play_game_sound(sound_type::effect, 24, 5);
		switch (v1) {
		case 1:
			game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemUpgrade>(DialogBoxId::ItemUpgrade)->m_mode = DialogBox_ItemUpgrade::mode::max_upgrade;
			break;
		case 2:
			game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemUpgrade>(DialogBoxId::ItemUpgrade)->m_mode = DialogBox_ItemUpgrade::mode::cannot_upgrade;
			break;
		case 3:
			game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemUpgrade>(DialogBoxId::ItemUpgrade)->m_mode = DialogBox_ItemUpgrade::mode::no_points;
			break;
		}
	}

	void HandleGizonItemUpgradeLeft(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyGizonItemUpgradeLeft>(data, msg_size);
		if (!pkt) return;
		game->on_game()->m_gizon_item_upgrade_left = pkt->left;
		switch (pkt->reason) {
		case 1:
			event_list_manager::get().add_event(hb::client::tr("notice.item_upgrade.available"), 10);
			break;
		}
	}

	void HandleGizonItemChange(CGame* game, char* data, uint32_t msg_size)
	{
		short v1;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyGizonItemChange>(data, msg_size);
		if (!pkt) return;
		v1 = static_cast<short>(pkt->item_index);
		if (v1 < 0 || v1 >= hb::shared::limits::MaxItems) return;
		if (!game->m_player->m_item_list[v1]) return;
		if (pkt->item_id > 0) game->m_player->m_item_list[v1]->m_id_num = pkt->item_id;
		game->m_player->m_item_list[v1]->m_instance.cur_durability = pkt->cur_durability;
		game->m_player->m_item_list[v1]->m_instance.item_color = pkt->item_color;
		game->m_player->m_item_list[v1]->m_instance.special_effect_value2 = pkt->spec_value2;
		game->m_player->m_item_list[v1]->load_attributes_from(*pkt);
		
		if (game->get_dialog_box_manager().is_enabled(DialogBoxId::ItemUpgrade) == true)
		{
			game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemUpgrade>(DialogBoxId::ItemUpgrade)->m_mode = DialogBox_ItemUpgrade::mode::success;
		}
		audio_manager::get().play_game_sound(sound_type::effect, 23, 5);
		switch (game->m_player->m_player_type) {
		case 1:
		case 2:
		case 3:
			audio_manager::get().play_game_sound(sound_type::character, 21, 0);
			break;
		case 4:
		case 5:
		case 6:
			audio_manager::get().play_game_sound(sound_type::character, 22, 0);
			break;
		}
	}

	void HandleItemPosList(CGame* game, char* data, uint32_t msg_size)
	{
		int i;
		short sX, sY;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyItemPosList>(data, msg_size);
		if (!pkt) return;
		for (i = 0; i < hb::shared::limits::MaxItems; i++) {
			sX = pkt->positions[i * 2];
			sY = pkt->positions[i * 2 + 1];
			if (game->m_player->m_item_list[i] != 0) {
				sX = static_cast<short>(std::clamp<int>(sX, hb::shared::limits::InventoryPosMinX, hb::shared::limits::InventoryPosMaxX));
				sY = static_cast<short>(std::clamp<int>(sY, hb::shared::limits::InventoryPosMinY, hb::shared::limits::InventoryPosMaxY));

				game->m_player->m_item_list[i]->m_x = sX;
				game->m_player->m_item_list[i]->m_y = sY;
			}
		}
	}

	void HandleItemSold(CGame* game, char* data, uint32_t msg_size)
	{
		game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::SellOrRepair);
	}

	void init_item_list(CGame* game, char* packet_data, uint32_t msg_size)
	{
		uint16_t total_items = 0;

		const auto* header = hb::net::PacketCast<hb::net::PacketResponseItemListHeader>(packet_data, msg_size);
		if (!header) return;
		total_items = header->item_count;

		const std::size_t bank_offset = sizeof(hb::net::PacketResponseItemListHeader)
			+ std::size_t{total_items} * sizeof(hb::net::PacketItemListEntry);
		if (total_items > hb::shared::limits::MaxItems || msg_size < bank_offset) return;
		const auto* bank_check = hb::net::PacketCast<hb::net::PacketResponseBankItemListHeader>(packet_data + bank_offset, msg_size - bank_offset);
		if (!bank_check || bank_check->bank_item_count > hb::shared::limits::MaxBankItems) return;
		const std::size_t mastery_offset = bank_offset + sizeof(hb::net::PacketResponseBankItemListHeader)
			+ std::size_t{bank_check->bank_item_count} * sizeof(hb::net::PacketBankListEntry);
		if (msg_size < mastery_offset + sizeof(hb::net::PacketResponseMasteryData)) return;

		for (int i = 0; i < hb::shared::limits::MaxItems; i++)
			game->m_item_order[i] = -1;

		for (int i = 0; i < DEF_MAXITEMEQUIPPOS; i++)
			game->m_item_equipment_status[i] = -1;

		inventory_manager::get().unlock_all();
		game->get_dialog_box_manager().get_dialog_as<DialogBox_Bank>(DialogBoxId::Bank)->m_mode = DialogBox_Bank::mode::list;

		for (int i = 0; i < hb::shared::limits::MaxItems; i++)
			if (game->m_player->m_item_list[i] != 0)
			{
				game->m_player->m_item_list[i].reset();
				inventory_manager::get().slot_changed(i);
			}

		for (int i = 0; i < hb::shared::limits::MaxBankItems; i++)
			if (game->m_player->m_bank_list[i] != 0)
			{
				game->m_player->m_bank_list[i].reset();
			}

		const auto* itemEntries = reinterpret_cast<const hb::net::PacketItemListEntry*>(header + 1);
		for (int i = 0; i < total_items; i++)
		{
			const auto& entry = itemEntries[i];
			game->m_player->m_item_list[i] = std::make_unique<CItem>();
			inventory_manager::get().slot_changed(i);
			game->m_player->m_item_list[i]->m_id_num = entry.item.item_id;
			game->m_player->m_item_list[i]->m_instance.count = entry.item.count;
			game->m_player->m_item_list[i]->m_x = 40;
			game->m_player->m_item_list[i]->m_y = 30;
			if (entry.is_equipped == 0) game->m_is_item_equipped[i] = false;
			else game->m_is_item_equipped[i] = true;
			CItem* cfg = hb::client::get_item_config(game, entry.item.item_id);
			if (game->m_is_item_equipped[i] == true && cfg)
			{
				game->m_item_equipment_status[cfg->m_equip_pos] = i;
			}
			game->m_player->m_item_list[i]->m_instance.cur_durability = entry.item.cur_durability;
			game->m_player->m_item_list[i]->m_instance.item_color = entry.item.item_color;
			game->m_player->m_item_list[i]->m_instance.special_effect_value1 = entry.item.special_effect_value1;
			game->m_player->m_item_list[i]->m_instance.special_effect_value2 = entry.item.special_effect_value2;
			game->m_player->m_item_list[i]->load_attributes_from(entry.item);
			game->m_item_order[i] = i;
			set_angelic_bonus(game, i);
		}

		const auto* bank_header = reinterpret_cast<const hb::net::PacketResponseBankItemListHeader*>(itemEntries + total_items);
		total_items = bank_header->bank_item_count;

		for (int i = 0; i < hb::shared::limits::MaxBankItems; i++)
			if (game->m_player->m_bank_list[i] != 0)
			{
				game->m_player->m_bank_list[i].reset();
			}

		const auto* bankEntries = reinterpret_cast<const hb::net::PacketBankListEntry*>(bank_header + 1);
		for (int i = 0; i < total_items; i++)
		{
			const auto& entry = bankEntries[i];
			game->m_player->m_bank_list[i] = std::make_unique<CItem>();
			game->m_player->m_bank_list[i]->m_id_num = entry.item.item_id;
			game->m_player->m_bank_list[i]->m_instance.count = entry.item.count;
			game->m_player->m_bank_list[i]->m_x = 40;
			game->m_player->m_bank_list[i]->m_y = 30;
			game->m_player->m_bank_list[i]->m_instance.cur_durability = entry.item.cur_durability;
			game->m_player->m_bank_list[i]->m_instance.item_color = entry.item.item_color;
			game->m_player->m_bank_list[i]->m_instance.special_effect_value1 = entry.item.special_effect_value1;
			game->m_player->m_bank_list[i]->m_instance.special_effect_value2 = entry.item.special_effect_value2;
			game->m_player->m_bank_list[i]->load_attributes_from(entry.item);
		}

		const auto* mastery = reinterpret_cast<const hb::net::PacketResponseMasteryData*>(bankEntries + total_items);

		for (int i = 0; i < hb::shared::limits::MaxMagicType; i++)
			game->m_player->m_magic_mastery[i] = mastery->magic_mastery[i];

		for (int i = 0; i < hb::shared::limits::MaxSkillType; i++)
		{
			game->m_player->m_skill_mastery[i] = static_cast<unsigned char>(mastery->skill_mastery[i]);
			if (game->m_skill_cfg_list[i] != 0)
				game->m_skill_cfg_list[i]->m_level = static_cast<int>(mastery->skill_mastery[i]);
		}

		int nItems = 0, nBank = 0, nMagic = 0, nSkills = 0;
		for (int i = 0; i < hb::shared::limits::MaxItems; i++) if (game->m_player->m_item_list[i]) nItems++;
		for (int i = 0; i < hb::shared::limits::MaxBankItems; i++) if (game->m_player->m_bank_list[i]) nBank++;
		for (int i = 0; i < hb::shared::limits::MaxMagicType; i++) if (game->m_player->m_magic_mastery[i] != 0) nMagic++;
		for (int i = 0; i < hb::shared::limits::MaxSkillType; i++) if (game->m_player->m_skill_mastery[i] != 0) nSkills++;
	}

	void retrieve_item_handler(CGame* game, char* data, uint32_t msg_size)
	{
		std::string txt;

		int j;
		// Any reply ends the wait, also one that cannot be applied
		game->get_dialog_box_manager().get_dialog_as<DialogBox_Bank>(DialogBoxId::Bank)->m_mode = DialogBox_Bank::mode::list;
		const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, msg_size);
		if (!header) return;
		if (header->msg_type != MsgType::Reject)
		{
			const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseRetrieveItem>(data, msg_size);
			if (!pkt) return;
			const int bank_item_index = pkt->bank_index;
			const int item_index = pkt->item_index;

			const bool indexes_valid = (bank_item_index >= 0) && (bank_item_index < hb::shared::limits::MaxBankItems)
				&& (item_index >= 0) && (item_index < hb::shared::limits::MaxItems);
			if (indexes_valid && game->m_player->m_bank_list[bank_item_index] != 0) {
				auto itemInfo = item_name_formatter::get().format(game->m_player->m_bank_list[bank_item_index].get());

				txt = std::format(RETIEVE_ITEM_HANDLER4, itemInfo.name.c_str());//""You took out %s."
				event_list_manager::get().add_event(txt.c_str(), 10);

				CItem* cfg_bank = hb::client::get_item_config(game, game->m_player->m_bank_list[bank_item_index]->m_id_num);
				const bool stackable = !cfg_bank || cfg_bank->is_stackable();

				if (stackable && game->m_player->m_item_list[item_index] != 0)
				{
					game->m_player->m_bank_list[bank_item_index].reset();
				}
				else
				{
					if (game->m_player->m_item_list[item_index] != 0)
					{
						// The server has moved the item; the lists agree again at the next item list (login or map change)
						hb::logger::warn("Bank retrieve: bag slot {} is occupied here, bank slot {} left as it was", item_index, bank_item_index);
						return;
					}
					short nX = 40;
					short nY = 30;
					NetworkMessageHandlers::find_free_inventory_spot(game, game->m_player->m_bank_list[bank_item_index]->m_id_num, nX, nY);
					game->m_player->m_item_list[item_index] = std::move(game->m_player->m_bank_list[bank_item_index]);
					inventory_manager::get().slot_changed(item_index);
					game->m_player->m_item_list[item_index]->m_x = nX;
					game->m_player->m_item_list[item_index]->m_y = nY;
					{
				hb::net::PacketRequestSetItemPos req{};
				req.header.msg_id = MsgId::RequestSetItemPos;
				req.header.msg_type = 0;
				req.dir = static_cast<uint8_t>(item_index);
				req.x = static_cast<int16_t>(nX);
				req.y = static_cast<int16_t>(nY);
				game->send_game_packet(req, false);
			}

					for (j = 0; j < hb::shared::limits::MaxItems; j++)
						if (game->m_item_order[j] == -1)
						{
							game->m_item_order[j] = static_cast<char>(item_index);
							break;
						}
					game->m_is_item_equipped[item_index] = false;
					inventory_manager::get().unlock_item(item_index);
				}
				for (j = 0; j <= hb::shared::limits::MaxBankItems - 2; j++)
				{
					if ((game->m_player->m_bank_list[j + 1] != 0) && (game->m_player->m_bank_list[j] == 0))
					{
						game->m_player->m_bank_list[j] = std::move(game->m_player->m_bank_list[j + 1]);
					}
				}
			}
			else
			{
				hb::logger::warn("Bank retrieve: no item here in bank slot {} (bag slot {})", bank_item_index, item_index);
			}
		}
	}
}
