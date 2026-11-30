#include "game.h"
#include "client_npc_config.h"
#include "event_list_manager.h"
#include "map_names.h"
#include "network_message_manager.h"
#include "packet/packet_entity.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include "dialog_box_ids.h"
#include "dialog_box_map.h"
#include "screen_on_game.h"
#include "audio_manager.h"
#include "agent_journal.h"
#include "dialog_box_guide_map.h"
#include "dialog_box_manager.h"
#include "effect_manager.h"
#include "floating_text_manager.h"
#include "game_mode_manager.h"
#include "global_def.h"
#include "map_data.h"
#include "object_id_range.h"
#include "sprite_residency.h"
#include "teleport_manager.h"
#include "weather_manager.h"
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <format>
#include <string>

using namespace hb::shared::net;
using namespace hb::shared::action;
using namespace hb::shared::direction;

namespace NetworkMessageHandlers {
	/// <summary>Stores one page of the crusade structure list; the last page clears the entries after it.</summary>
	/// <tags>crusade, map status, structures, guide map, protocol 5</tags>
	/// <remarks>The page's entries fill the structure list from first_index. A message too short for them, or whose run leaves the list, is ignored.</remarks>
	void HandleMapStatusNext(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* page = hb::net::PacketCast<hb::net::PacketNotifyCrusadeMapPage>(data, msg_size);
		if (!page) return;
		int index = page->first_index;
		const int count = page->count;
		if (index < 0 || index + count > hb::shared::limits::MaxCrusadeStructures
			|| msg_size < sizeof(hb::net::PacketNotifyCrusadeMapPage) + static_cast<std::size_t>(count) * sizeof(hb::net::PacketNotifyMapStatusEntry)) return;
		game->m_status_map_name.assign(page->map_name, strnlen(page->map_name, sizeof(page->map_name)));

		auto& structures = game->on_game()->m_crusade_structure_info;
		const auto* entries = reinterpret_cast<const hb::net::PacketNotifyMapStatusEntry*>(page + 1);
		for (int i = 0; i < count; i++, index++)
		{
			structures[index].type = entries[i].type;
			structures[index].x = entries[i].x;
			structures[index].y = entries[i].y;
			structures[index].side = entries[i].side;
		}

		if (page->is_last != 0)
		{
			for (; index < hb::shared::limits::MaxCrusadeStructures; index++)
			{
				structures[index].type = 0;
				structures[index].x = 0;
				structures[index].y = 0;
				structures[index].side = 0;
			}
		}
	}

	void HandleLockedMap(CGame* game, char* data, uint32_t msg_size)
	{
		int v1;
		char txt[120]{};
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyLockedMap>(data, msg_size);
		if (!pkt) return;
		v1 = pkt->seconds_left;
		memcpy(txt, pkt->map_name, sizeof(pkt->map_name));

		std::string msgBuf;
		msgBuf = std::format(NOTIFY_MSG_HANDLER3, v1, hb::client::map_names::get_official_map(game, txt).name);
		hb::client::set_top_msg(game, msgBuf.c_str(), 10);
		audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
	}

	void HandleShowMap(CGame* game, char* data, uint32_t msg_size)
	{
		uint16_t w1, w2;
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyShowMap>(data, msg_size);
		if (!pkt) return;
		w1 = pkt->map_id;
		w2 = pkt->map_type;
		auto& dialogs = game->get_dialog_box_manager();
		if (w2 != 0)
		{
			dialogs.enable_dialog_box(DialogBoxId::Map, 0, w1, 0);
			return;
		}
		// map_type 0: the server has no frame for this map; the client's map kit may still have it. Check
		// first: an already open dialog stays enabled when on_enable refuses, hiding the no-map message.
		if (DialogBox_Map::kit_has_map(game->m_map_name))
			dialogs.enable_dialog_box(DialogBoxId::Map, 0, w1, 0);
		if (!dialogs.is_enabled(DialogBoxId::Map))
			event_list_manager::get().add_event(NOTIFYMSG_SHOW_MAP1, 10);
	}

	bool map_data_fits(const char* data, std::size_t size)
	{
		std::size_t used = sizeof(hb::net::PacketMapDataHeader);
		const auto* header = hb::net::PacketCast<hb::net::PacketMapDataHeader>(data, size);
		if (!header) return false;
		const auto take = [&](std::size_t bytes) { used += bytes; return used <= size; };
		const auto take_object = [&]()
		{
			const auto* base = hb::net::PacketCast<hb::net::PacketMapDataObjectBase>(data + used, size - used);
			if (!base) return false;
			// An id outside both ranges refuses the block, as EntityUpdates does: it would index past the id cache.
			const bool is_player = hb::shared::object_id::is_player_id(base->object_id);
			const auto kind = is_player ? hb::shared::entity_kind::player : hb::shared::entity_kind::creature;
			if (!hb::net::entity_kind_matches_id(kind, base->object_id)) return false;
			return take(is_player
				? sizeof(hb::net::PacketMapDataObjectPlayer) : sizeof(hb::net::PacketMapDataObjectNpc));
		};
		for (int i = 0; i < header->total; i++)
		{
			const auto* entry = hb::net::PacketCast<hb::net::PacketMapDataEntryHeader>(data + used, size - used);
			if (!entry || !take(sizeof(hb::net::PacketMapDataEntryHeader))) return false;
			const auto flags = entry->flags;
			if ((flags & 0x01) && !take_object()) return false;
			if ((flags & 0x02) && !take_object()) return false;
			if ((flags & 0x04) && !take(sizeof(hb::net::PacketMapDataItem))) return false;
			if ((flags & 0x08) && !take(sizeof(hb::net::PacketMapDataDynamicObject))) return false;
		}
		return true;
	}

	/// <summary>Returns a map block's dir byte as a direction; a value past 8 becomes south, since a facing indexes the draw tables.</summary>
	static direction facing_of(std::uint8_t dir)
	{
		return dir <= direction_count ? static_cast<direction>(dir) : direction::south;
	}

	void read_map_data(CGame* game, short pivot_x, short pivot_y, const char* packet_data, std::size_t size)
	{
		char header_byte = 0;
		direction move_dir = direction{};
		std::string name;
		short total_entries = 0, map_x = 0, map_y = 0, owner_type = 0, dynamic_type = 0;
		short npc_config_id = -1;
		hb::shared::entity::PlayerStatus status;
		hb::shared::entity::PlayerAppearance appearance;
		uint16_t object_id = 0;
		uint16_t dynamic_object_id = 0;

		const char* cursor = packet_data;
		// Each cast below advances cursor only past bytes it has already fit, so cursor never passes size.
		const auto remaining = [&]() { return size - static_cast<std::size_t>(cursor - packet_data); };
		game->m_vdl_x = pivot_x; // Valid Data Loc-X
		game->m_vdl_y = pivot_y;

		const auto* mapHeader = hb::net::PacketCast<hb::net::PacketMapDataHeader>(cursor, remaining());
		if (!mapHeader) return;
		total_entries = mapHeader->total;
		cursor += sizeof(hb::net::PacketMapDataHeader);
		for (int i = 1; i <= total_entries; i++)
		{
			const auto* entry = hb::net::PacketCast<hb::net::PacketMapDataEntryHeader>(cursor, remaining());
			if (!entry) return;
			map_x = entry->x;
			map_y = entry->y;
			header_byte = entry->flags;
			cursor += sizeof(hb::net::PacketMapDataEntryHeader);
			if (header_byte & 0x01) // object ID
			{
				const auto* objBase = hb::net::PacketCast<hb::net::PacketMapDataObjectBase>(cursor, remaining());
				if (!objBase) return;
				if (hb::shared::object_id::is_player_id(objBase->object_id))
				{
					const auto* obj = hb::net::PacketCast<hb::net::PacketMapDataObjectPlayer>(cursor, remaining());
					if (!obj) return;
					object_id = obj->base.object_id;
					owner_type = obj->type;
					move_dir = facing_of(obj->dir);
					appearance = obj->appearance;
					status = obj->status;
					name.clear();
					name.assign(obj->name, strnlen(obj->name, sizeof(obj->name)));
					cursor += sizeof(hb::net::PacketMapDataObjectPlayer);
				}
				else // NPC
				{
					const auto* obj = hb::net::PacketCast<hb::net::PacketMapDataObjectNpc>(cursor, remaining());
					if (!obj) return;
					object_id = obj->base.object_id;
					npc_config_id = obj->config_id;
					owner_type = hb::client::resolve_npc_type(game, npc_config_id);
					move_dir = facing_of(obj->dir);
					appearance.SetFromNpcAppearance(obj->appearance);
					status.SetFromEntityStatus(obj->status);
					name.clear();
					name.assign(obj->name, strnlen(obj->name, sizeof(obj->name)));
					cursor += sizeof(hb::net::PacketMapDataObjectNpc);
				}
				{
					game->m_map_data->set_owner(object_id, pivot_x + map_x, pivot_y + map_y, owner_type, move_dir, appearance, status, name, Type::stop, 0, 0, 0, 0, 0, npc_config_id);
				}
			}
			if (header_byte & 0x02) // object ID
			{
				const auto* objBase = hb::net::PacketCast<hb::net::PacketMapDataObjectBase>(cursor, remaining());
				if (!objBase) return;
				if (hb::shared::object_id::is_player_id(objBase->object_id))
				{
					const auto* obj = hb::net::PacketCast<hb::net::PacketMapDataObjectPlayer>(cursor, remaining());
					if (!obj) return;
					object_id = obj->base.object_id;
					owner_type = obj->type;
					move_dir = facing_of(obj->dir);
					appearance = obj->appearance;
					status = obj->status;
					name.clear();
					name.assign(obj->name, strnlen(obj->name, sizeof(obj->name)));
					cursor += sizeof(hb::net::PacketMapDataObjectPlayer);
				}
				else // NPC
				{
					const auto* obj = hb::net::PacketCast<hb::net::PacketMapDataObjectNpc>(cursor, remaining());
					if (!obj) return;
					object_id = obj->base.object_id;
					npc_config_id = obj->config_id;
					owner_type = hb::client::resolve_npc_type(game, npc_config_id);
					move_dir = facing_of(obj->dir);
					appearance.SetFromNpcAppearance(obj->appearance);
					status.SetFromEntityStatus(obj->status);
					name.clear();
					name.assign(obj->name, strnlen(obj->name, sizeof(obj->name)));
					cursor += sizeof(hb::net::PacketMapDataObjectNpc);
				}
				{ game->m_map_data->set_dead_owner(object_id, pivot_x + map_x, pivot_y + map_y, owner_type, move_dir, appearance, status, name, npc_config_id); }
			}
			if (header_byte & 0x04)
			{
				const auto* item = hb::net::PacketCast<hb::net::PacketMapDataItem>(cursor, remaining());
				if (!item) return;
				hb::shared::item::item_instance_data idata;
				short map_item_id = item->item_id;
				idata.count = static_cast<uint64_t>(std::max<std::int16_t>(item->count, 0));
				idata.item_color = static_cast<int8_t>(item->color);
				idata.custom_made = item->custom_made;
				idata.prefix_type = item->prefix_type;
				idata.prefix_value = item->prefix_value;
				idata.secondary_type = item->secondary_type;
				idata.secondary_value = item->secondary_value;
				idata.enchant_bonus = item->enchant_bonus;
				cursor += sizeof(hb::net::PacketMapDataItem);
				game->m_map_data->set_item(pivot_x + map_x, pivot_y + map_y, map_item_id, idata, false);
			}
			if (header_byte & 0x08) // Dynamic object
			{
				const auto* dyn = hb::net::PacketCast<hb::net::PacketMapDataDynamicObject>(cursor, remaining());
				if (!dyn) return;
				dynamic_object_id = dyn->object_id;
				dynamic_type = dyn->type;
				cursor += sizeof(hb::net::PacketMapDataDynamicObject);
				game->m_map_data->set_dynamic_object(pivot_x + map_x, pivot_y + map_y, dynamic_object_id, dynamic_type, false);
			}
		}
	}

	void dynamic_object_handler(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketEventDynamicObject>(data, msg_size);
		if (!pkt) return;

		switch (pkt->header.msg_type) {
		case MsgType::Confirm:// Dynamic Object
			game->m_map_data->set_dynamic_object(pkt->x, pkt->y, pkt->object_id, pkt->type, true);
			break;

		case MsgType::Reject:// Dynamic object
			game->m_map_data->set_dynamic_object(pkt->x, pkt->y, pkt->object_id, 0, true);
			break;
		}
	}

	void init_data_response_handler(CGame* game, char* packet_data, uint32_t msg_size)
	{
		short pivot_x = 0, pivot_y = 0;
		std::string text, prev_location;

		char map_filename[32]{};

		const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseInitDataHeader>(packet_data, msg_size);
		if (!pkt) return;
		const char* cursor = packet_data + sizeof(hb::net::PacketResponseInitDataHeader);
		const std::size_t map_data_size = msg_size - sizeof(hb::net::PacketResponseInitDataHeader);
		if (!map_data_fits(cursor, map_data_size)) return;
		// set_owner reads an id past NpcMax as an update without a body, whose tile it does not check.
		if (hb::shared::object_id::IsNearbyOffset(static_cast<uint16_t>(pkt->player_object_id))) return;

		game->m_player->m_paralyze = false;
		game->m_map_data->init();
#ifdef DEF_CLAUDE_TESTING
		game->m_entity_test = CGame::entity_test_hooks{}; // a new map: held frames and armed hooks belong to the old one
#endif

		game->m_monster_id = 0;
		game->m_monster_event_time = 0;

		game->get_dialog_box_manager().disable_npc_dialogs();

		game->m_player->m_Controller.set_command(Type::stop);
		game->m_player->clear_pending_knockback();
		game->m_player->m_Controller.action().reset();
		game->on_game()->m_is_get_pointing_mode = false;
		game->on_game()->m_point_command_type = -1;
		game->on_game()->m_ilusion_owner_h = 0;
		game->on_game()->m_ilusion_owner_type = 0;
		teleport_manager::get().set_requested(false);
		game->m_player->m_is_confusion = false;
		game->on_game()->m_skill_using_status = false;

		game->on_game()->release_item_use();

		game->m_restart_count = -1;
		game->m_restart_count_time = 0;

		if (game->m_effect_manager) game->m_effect_manager->clear_all_effects();

		weather_manager::get().reset_particles();

		game->get_floating_text().clear_all();

		game->m_player->m_player_object_id = pkt->player_object_id;
		pivot_x = pkt->pivot_x;
		pivot_y = pkt->pivot_y;
		game->m_player->m_player_type = pkt->player_type;
		game->m_player->m_playerAppearance = pkt->appearance;
		game->m_player->m_playerStatus = pkt->status;

		if (game->m_player->m_playerStatus.illusion_movement)
		{
			game->m_illusion_mvt = true;
		}
		else
		{
			game->m_illusion_mvt = false;
		}

		game->m_player->m_is_gm_mode = game->m_player->m_playerStatus.gm_mode;
		game->m_map_name.assign(pkt->map_name, strnlen(pkt->map_name, sizeof(pkt->map_name)));
		const hb::client::map_names::official_map official_map = hb::client::map_names::get_official_map(game, game->m_map_name);
		game->m_map_index = official_map.index;
		game->m_map_message = official_map.name;
		game->get_dialog_box_manager().get_dialog_as<DialogBox_GuideMap>(DialogBoxId::GuideMap)->load_map(game->m_map_name);
		if (game->m_map_index < 0)
		{
			game->get_dialog_box_manager().get_dialog_box(DialogBoxId::GuideMap)->m_size_x = -1;
			game->get_dialog_box_manager().get_dialog_box(DialogBoxId::GuideMap)->m_size_y = -1;
		}
		else
		{
			game->get_dialog_box_manager().get_dialog_box(DialogBoxId::GuideMap)->m_size_x = 128;
			game->get_dialog_box_manager().get_dialog_box(DialogBoxId::GuideMap)->m_size_y = 128;
			game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::GuideMap, 0, 0, 0);
		}

		prev_location = game->m_cur_location;
		game->m_cur_location.assign(pkt->cur_location, strnlen(pkt->cur_location, sizeof(pkt->cur_location)));

		weather_manager::get().set_ambient_light(static_cast<char>(pkt->sprite_alpha));

		weather_manager::get().set_weather_status(static_cast<char>(pkt->weather_status));
		switch (weather_manager::get().get_ambient_light()) { // Xmas bulbs
			// Will be sent by server if DayTime is 3 (and a snowy weather)
		case 1:	game->on_game()->m_is_xmas = false; break;
		case 2: game->on_game()->m_is_xmas = false; break;
		case 3: // Snoopy Special night with chrismas bulbs
			if (weather_manager::get().get_weather_status() > 3) game->on_game()->m_is_xmas = true;
			else game->on_game()->m_is_xmas = false;
			weather_manager::get().set_xmas(game->on_game()->m_is_xmas);
			weather_manager::get().set_ambient_light(2);
			break;
		}
		game->m_player->m_contribution = pkt->contribution;
		game->m_player->m_hp = pkt->hp;
		game->m_discount = static_cast<char>(pkt->discount);

		{
			char ws = weather_manager::get().get_weather_status();
			if (ws != 0)
			{
				weather_manager::get().set_weather(true, ws);
				if (ws >= 4 && ws <= 6 && audio_manager::get().is_music_enabled())
					hb::client::start_bgm(game);
			}
			else weather_manager::get().set_weather(false, 0);
		}

		// Lowercase map name for case-sensitive filesystem compatibility
		std::string lower_map_name = game->m_map_name;
		std::transform(lower_map_name.begin(), lower_map_name.end(), lower_map_name.begin(),
			[](unsigned char c) { return static_cast<char>(std::tolower(c)); });

		std::memset(map_filename, 0, sizeof(map_filename));
		std::snprintf(map_filename + strlen(map_filename), sizeof(map_filename) - strlen(map_filename), "%s", "mapdata/");
		// Every defaultmw map shares one map file
		if (lower_map_name.starts_with("defaultmw"))
		{
			std::snprintf(map_filename + strlen(map_filename), sizeof(map_filename) - strlen(map_filename), "%s", "mw/defaultmw");
		}
		else
		{
			std::snprintf(map_filename + strlen(map_filename), sizeof(map_filename) - strlen(map_filename), "%s", lower_map_name.c_str());
		}

		std::snprintf(map_filename + strlen(map_filename), sizeof(map_filename) - strlen(map_filename), "%s", ".amd");
		const bool map_opened = game->m_map_data->open_map_data_file(map_filename);

		game->m_map_data->m_pivot_x = pivot_x;
		game->m_map_data->m_pivot_y = pivot_y;
		if (map_opened)
			hb::client::pin_map_tile_sprites(game);
		else
			game->m_map_tile_sprite_pins.clear();  // no map read: nothing of it to keep

		game->m_player->m_player_x = pivot_x + hb::shared::view::PlayerPivotOffsetX;
		game->m_player->m_player_y = pivot_y + hb::shared::view::PlayerPivotOffsetY;

		game->m_player->m_player_dir = direction::south;
#ifdef DEF_CLAUDE_TESTING
		hb::client::journal_record(hb::client::journal_channel::state_map, "map_changed", [&](hb::client::journal_fields& fields)
		{
			fields.add("map", game->m_map_name).add("location", game->m_cur_location);
		});
		hb::client::journal_record(hb::client::journal_channel::state_player, "player_entered", [&](hb::client::journal_fields& fields)
		{
			fields.add("name", game->m_player->m_player_name).add("object_id", game->m_player->m_player_object_id)
				.add("x", game->m_player->m_player_x).add("y", game->m_player->m_player_y).add("map", game->m_map_name);
		});
#endif

		game->m_map_data->set_owner(game->m_player->m_player_object_id, game->m_player->m_player_x, game->m_player->m_player_y, game->m_player->m_player_type, game->m_player->m_player_dir,
			game->m_player->m_playerAppearance, // v1.4
			game->m_player->m_playerStatus, game->m_player->m_player_name,
			Type::stop, 0, 0, 0);

		game->m_Camera.snap_to((game->m_player->m_player_x - VIEW_CENTER_TILE_X()) * 32 - 16, (game->m_player->m_player_y - VIEW_CENTER_TILE_Y()) * 32 - 16);
		read_map_data(game, pivot_x + hb::shared::view::MapDataBufferX, pivot_y + hb::shared::view::MapDataBufferY, cursor, map_data_size);
		text = std::format(INITDATA_RESPONSE_HANDLER1, game->m_map_message);
		event_list_manager::get().add_event(text.c_str(), 10);

		game->get_dialog_box_manager().get_dialog_box(DialogBoxId::WarningBattleArea)->m_x = 150;
		game->get_dialog_box_manager().get_dialog_box(DialogBoxId::WarningBattleArea)->m_y = 130;

		if ((game->m_cur_location.starts_with("middleland"))
			|| (game->m_cur_location.starts_with("dglv2"))
			|| (game->m_cur_location.starts_with("middled1n")))
			game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::WarningBattleArea, 0, 0, 0);

		game->m_is_server_changing = false;

		if (teleport_manager::get().get_state() == teleport_state::awaiting_data)
			teleport_manager::get().on_map_loaded();

		// Screen_OnGame is already active — clear the waiting overlay when all data is ready
		game->m_init_data_ready = true;
		if (game->m_configs_ready) {
			GameModeManager::clear_overlay();
		}

		if (game->m_player->m_playerAppearance.is_walking)
			game->m_player->m_is_combat_mode = true;
		else game->m_player->m_is_combat_mode = false;
	}
} // namespace NetworkMessageHandlers
