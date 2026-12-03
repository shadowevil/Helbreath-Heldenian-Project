// screen_on_game_draw_objects.cpp: Screen_OnGame partial implementation — draw_objects coordinator + dispatchers

#include <random>
#include "screen_on_game.h"
#include "game.h"
#include "client_items.h"
#include "panel_kit.h"
#include "client_npc_config.h"
#include "action/action_handlers.h"
#include "weather_manager.h"
#include "item_name_formatter.h"
#include "item_tooltip.h"
#include "item/item_instance_data.h"
#include "item_sprite_metadata.h"
#include "render_helpers.h"
#include "entity_render_state.h"
#include "config_manager.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "localization.h"
#include "server_text.h"
#include "teleport_manager.h"
#include "dialog_box_party.h"
#include "packet/shared_packets.h"
#include "packet_send_helpers.h"
#include "net_messages.h"
#include "object_shadows.h"
#include "world_art.h"
#include "effect_sprites.h"
#include <cmath>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>



namespace dynamic_object = hb::shared::dynamic_object;

using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::net;

using namespace hb::shared::item;
using namespace hb::client::config;
using namespace hb::client::sprite_id;

// --- Sub-pixel entity draws (HH-0141) ---

void Screen_OnGame::place_entity_draws(int data_x, int data_y)
{
	// The world itself sits on whole pixels until the composite's shift; the followed player's fraction cancels
	// that shift, to the target's resolution
	float own_x = 0.0f;
	float own_y = 0.0f;
	if (data_x >= 0 && data_x < MapDataSizeX && data_y >= 0 && data_y < MapDataSizeY)
	{
		const EntityMotion& motion = m_game->m_map_data->m_data[data_x][data_y].m_motion;
		own_x = motion.m_current_offset_x - std::trunc(motion.m_current_offset_x);
		own_y = motion.m_current_offset_y - std::trunc(motion.m_current_offset_y);
	}
	m_game->m_Renderer->set_world_draw_offset(own_x, own_y);
	// Names follow the offset as applied (snapped to the target's resolution), not as asked
	m_world_overlay.follow(hb::client::world_overlay_queue::shift_now(m_game->m_Camera, m_game->m_Renderer));
}

// --- DrawObject dispatchers: the action's row picks the renderer function (action/action_handlers.h) ---

hb::shared::sprite::BoundRect Screen_OnGame::draw_object_for(const hb::client::action::action_handler& handler, int indexX, int indexY, int sX, int sY, bool trans, uint32_t time)
{
	if (handler.draw_player == nullptr || handler.draw_npc == nullptr)
		return {0, -1, 0, 0};
	if (m_game->m_entity_state.is_player())
		return (m_player_renderer.*handler.draw_player)(indexX, indexY, sX, sY, trans, time);
	else
		return (m_npc_renderer.*handler.draw_npc)(indexX, indexY, sX, sY, trans, time);
}

hb::shared::sprite::BoundRect Screen_OnGame::draw_object_on_dead(int indexX, int indexY, int sX, int sY, bool trans, uint32_t time)
{
	if (m_game->m_entity_state.is_player())
		return m_player_renderer.draw_dead(indexX, indexY, sX, sY, trans, time);
	else
		return m_npc_renderer.draw_dead(indexX, indexY, sX, sY, trans, time);
}

// --- draw_objects coordinator ---

void Screen_OnGame::draw_objects(short pivot_x, short pivot_y, short div_x, short div_y, short mod_x, short mod_y, short mouse_x, short mouse_y)
{
	int ix, iy, indexX, indexY, dX, dY, dvalue;
	uint8_t item_color;
	bool is_player_drawed = false;
	bool ret = false;
	short dynamic_object, dynamic_object_frame;
	char dynamic_object_data1, dynamic_object_data2, dynamic_object_data3, dynamic_object_data4;
	// Xmas tree bulb positions — static arrays shared across all trees (same bulb pattern each frame).
	// 100 entries matches the loop count at line ~725; indexed by j in [0..99].
	static int ix1[100];
	static int iy2[100];
	static int xmas_tree_bulb_delay = 76;
	int idelay = 75;

	int item_selectedx, item_selectedy;
	short item_id;
	short item_selected_id = 0;
	hb::shared::item::item_instance_data item_selected;

	int res_x = LOGICAL_MAX_X();
	int res_y = LOGICAL_MAX_Y();
	int res_msy = LOGICAL_HEIGHT() - 49;

	m_ground_item_tooltip.clear();
	if (div_y < 0 || div_x < 0) return;

	CursorTarget::begin_frame(mouse_x, mouse_y);

	uint32_t time = m_game->m_cur_time;

	const short mapMinX = m_game->m_map_data->m_pivot_x;
	const short mapMaxX = m_game->m_map_data->m_pivot_x + MapDataSizeX;
	const short mapMinY = m_game->m_map_data->m_pivot_y;
	const short mapMaxY = m_game->m_map_data->m_pivot_y + MapDataSizeY;

	// Buffer: 7 tiles around visible area for smooth object sliding
	// Extra 2 tiles on bottom for layering/depth sorting of tall objects
	constexpr int TILE_SIZE = 32;
	constexpr int BUFFER_TILES = 7;
	constexpr int EXTRA_BOTTOM_TILES = 2;  // For depth sorting of tall objects

	const int visibleTilesX = (res_x / TILE_SIZE) + 1;  // ~20 tiles
	const int visibleTilesY = (res_y / TILE_SIZE) + 1;  // ~15 tiles

	const int startTileX = -BUFFER_TILES;
	const int endTileX = visibleTilesX + BUFFER_TILES;
	const int startTileY = -BUFFER_TILES;
	const int endTileY = visibleTilesY + BUFFER_TILES + EXTRA_BOTTOM_TILES;

	const int visMinX = -mod_x;
	const int visMaxX = res_x + 16;
	const int visMinY = -mod_y;
	const int visMaxY = res_y + 32 + 16;

	// Dock shadows lie under every object, so they go down before any (object_shadows.json under_objects, HH-0609)
	for (int tileY = startTileY; tileY <= endTileY; tileY++)
	{
		const int cell_y = div_y + pivot_y + tileY;
		for (int tileX = startTileX; tileX <= endTileX; tileX++)
		{
			const int cell_x = div_x + pivot_x + tileX;
			if (cell_x >= 0 && cell_x < 752 && cell_y >= 0 && cell_y < 752)
				hb::client::draw_under_object_shadow(*m_game, m_game->m_map_data->m_tile[cell_x][cell_y].m_object,
					tileX * TILE_SIZE - mod_x - 16, tileY * TILE_SIZE - mod_y - 16);
		}
	}

	for (int tileY = startTileY; tileY <= endTileY; tileY++)
	{
		indexY = div_y + pivot_y + tileY;
		iy = tileY * TILE_SIZE - mod_y;

		for (int tileX = startTileX; tileX <= endTileX; tileX++)
		{
			indexX = div_x + pivot_x + tileX;
			ix = tileX * TILE_SIZE - mod_x;

			dynamic_object = 0;
			ret = false;
			if ((ix >= visMinX) && (ix <= visMaxX) && (iy >= visMinY) && (iy <= visMaxY))
			{
				m_game->m_entity_state.m_object_id = m_game->m_entity_state.m_owner_type = 0; m_game->m_entity_state.m_status.clear();
				m_game->m_entity_state.m_appearance.clear();
				m_game->m_entity_state.m_dir = direction{}; m_game->m_entity_state.m_frame = 0;
				m_game->m_entity_state.m_effect_type = m_game->m_entity_state.m_effect_frame = m_game->m_entity_state.m_chat_index = 0;
				m_game->m_entity_state.m_name.clear();
				if ((indexX < mapMinX) || (indexX >= mapMaxX) ||
					(indexY < mapMinY) || (indexY >= mapMaxY))
				{
					item_id = 0;
					ret = false;
					item_color = 0;
				}
				else
				{
					m_game->m_entity_state.m_data_x = dX = indexX - mapMinX;
					m_game->m_entity_state.m_data_y = dY = indexY - mapMinY;
					m_game->m_entity_state.m_object_id = m_game->m_map_data->m_data[dX][dY].m_dead_object_id;
					m_game->m_entity_state.m_owner_type = m_game->m_map_data->m_data[dX][dY].m_dead_owner_type;
					m_game->m_entity_state.m_npc_config_id = m_game->m_map_data->m_data[dX][dY].m_dead_npc_config_id;
					m_game->m_entity_state.m_dir = m_game->m_map_data->m_data[dX][dY].m_dead_dir;
					m_game->m_entity_state.m_appearance = m_game->m_map_data->m_data[dX][dY].m_dead_appearance;
					m_game->m_entity_state.m_frame = m_game->m_map_data->m_data[dX][dY].m_dead_owner_frame;
					m_game->m_entity_state.m_chat_index = m_game->m_map_data->m_data[dX][dY].m_dead_chat_msg;
					m_game->m_entity_state.m_status = m_game->m_map_data->m_data[dX][dY].m_deadStatus;
					m_game->m_entity_state.set_name(m_game->m_map_data->m_data[dX][dY].m_dead_owner_name);
					item_id = m_game->m_map_data->m_data[dX][dY].m_item_id;
					item_color = m_game->m_map_data->m_data[dX][dY].m_item.item_color;
					dynamic_object = m_game->m_map_data->m_data[dX][dY].m_dynamic_object_type;
					dynamic_object_frame = static_cast<short>(m_game->m_map_data->m_data[dX][dY].m_dynamic_object_frame);
					dynamic_object_data1 = m_game->m_map_data->m_data[dX][dY].m_dynamic_object_data_1;
					dynamic_object_data2 = m_game->m_map_data->m_data[dX][dY].m_dynamic_object_data_2;
					dynamic_object_data3 = m_game->m_map_data->m_data[dX][dY].m_dynamic_object_data_3;
					dynamic_object_data4 = m_game->m_map_data->m_data[dX][dY].m_dynamic_object_data_4;

					ret = true;
				}

				if (const CItem* ground_config = ret ? hb::client::get_item_config(m_game, item_id) : nullptr)
				{
					auto ground_draw = hb::client::get_item_draw(m_game, ground_config->m_display_id, item_atlas::ground, ground_config->sprite_is_female());

					auto rect = ground_draw.sprite->GetFrameRect(ground_draw.frame);
					int cx = ix + (TILE_SIZE - rect.width) / 2 - (TILE_SIZE / 2);
					int cy = iy + (TILE_SIZE - rect.height) / 2 - (TILE_SIZE / 2);

					auto params = m_game->m_color_palette.tint(item_color);
					params.m_ignore_pivot = true;
					ground_draw.sprite->draw(cx, cy, ground_draw.frame, params);

					if (hb::shared::input::is_shift_down() && mouse_x >= ix - 16 && mouse_y >= iy - 16 && mouse_x <= ix + 16 && mouse_y <= iy + 16) {
						item_selected_id = m_game->m_map_data->m_data[dX][dY].m_item_id;
						item_selected = m_game->m_map_data->m_data[dX][dY].m_item;
						item_selectedx = ix;
						item_selectedy = iy;
					}

					CursorTarget::test_ground_item(ix, iy, res_msy);
				}

				if ((ret == true) && (m_game->m_entity_state.m_object_id != 0))
				{
					auto dead_bounds = draw_object_on_dead(indexX, indexY, ix, iy, false, time);

					if (m_game->m_entity_state.is_player())
					{
						TargetObjectInfo info = {};
						info.m_object_id = m_game->m_entity_state.m_object_id;
						info.m_map_x = indexX;
						info.m_map_y = indexY;
						info.m_screen_x = ix;
						info.m_screen_y = iy;
						info.m_data_x = m_game->m_entity_state.m_data_x;
						info.m_data_y = m_game->m_entity_state.m_data_y;
						info.m_owner_type = m_game->m_entity_state.m_owner_type;
						info.m_npc_config_id = m_game->m_entity_state.m_npc_config_id;
						info.m_action = ObjectDead;
						info.m_direction = m_game->m_entity_state.m_dir;
						info.m_frame = m_game->m_entity_state.m_frame;
						info.m_name = m_game->m_entity_state.m_name;
						info.m_appearance = m_game->m_entity_state.m_appearance;
						info.m_status = m_game->m_entity_state.m_status;
						info.m_type = FocusedObjectType::DeadBody;
						CursorTarget::test_object(dead_bounds, info, iy, res_msy);
					}
				}

				m_game->m_entity_state.m_object_id = m_game->m_entity_state.m_owner_type = 0; m_game->m_entity_state.m_status.clear();
				m_game->m_entity_state.m_appearance.clear();
				m_game->m_entity_state.m_frame = 0; m_game->m_entity_state.m_dir = direction{};
				m_game->m_entity_state.m_effect_type = m_game->m_entity_state.m_effect_frame = m_game->m_entity_state.m_chat_index = 0;
				m_game->m_entity_state.m_name.clear();

				if ((indexX < mapMinX) || (indexX >= mapMaxX) ||
					(indexY < mapMinY) || (indexY >= mapMaxY))
				{
					item_id = 0;
					ret = false;
				}
				else
				{
					m_game->m_entity_state.m_data_x = dX = indexX - mapMinX;
					m_game->m_entity_state.m_data_y = dY = indexY - mapMinY;
					m_game->m_entity_state.m_object_id = m_game->m_map_data->m_data[dX][dY].m_object_id;
					m_game->m_entity_state.m_owner_type = m_game->m_map_data->m_data[dX][dY].m_owner_type;
					m_game->m_entity_state.m_npc_config_id = m_game->m_map_data->m_data[dX][dY].m_npc_config_id;
					m_game->m_entity_state.m_action = m_game->m_map_data->m_data[dX][dY].m_animation.m_action;
					m_game->m_entity_state.m_status = m_game->m_map_data->m_data[dX][dY].m_status;
					m_game->m_entity_state.m_dir = m_game->m_map_data->m_data[dX][dY].m_animation.m_dir;
					m_game->m_entity_state.m_appearance = m_game->m_map_data->m_data[dX][dY].m_appearance;
					m_game->m_entity_state.m_frame = m_game->m_map_data->m_data[dX][dY].m_animation.m_current_frame;
					m_game->m_entity_state.m_chat_index = m_game->m_map_data->m_data[dX][dY].m_chat_msg;
					m_game->m_entity_state.m_effect_type = m_game->m_map_data->m_data[dX][dY].m_effect_type;
					m_game->m_entity_state.m_effect_frame = m_game->m_map_data->m_data[dX][dY].m_effect_frame;

					m_game->m_entity_state.set_name(m_game->m_map_data->m_data[dX][dY].m_owner_name);
					ret = true;

					if (m_ilusion_owner_h != 0)
					{
						if ((m_game->m_entity_state.m_name != m_game->m_player->m_player_name) && (!hb::shared::owner::is_npc(m_game->m_entity_state.m_owner_type)))
						{
							m_game->m_entity_state.m_owner_type = m_ilusion_owner_type;
							m_game->m_entity_state.m_status = m_game->m_player->m_illusionStatus;
							m_game->m_entity_state.m_appearance = m_game->m_player->m_illusionAppearance;
						}
					}
				}

				if ((ret == true) && (!m_game->m_entity_state.m_name.empty()))
				{
					m_game->m_entity_state.m_move_offset_x = 0;
					m_game->m_entity_state.m_move_offset_y = 0;
					hb::shared::sprite::BoundRect bounds = {0, -1, 0, 0};
					place_entity_draws(dX, dY);
					if (const auto* handler = hb::client::action::find_handler(m_game->m_entity_state.m_action))
						bounds = draw_object_for(*handler, indexX, indexY, ix, iy, false, time);
					place_entity_draws(-1, 0);

					TargetObjectInfo info = {};
					info.m_object_id = m_game->m_entity_state.m_object_id;
					info.m_map_x = indexX;
					info.m_map_y = indexY;
					info.m_screen_x = ix;
					info.m_screen_y = iy;
					info.m_data_x = m_game->m_entity_state.m_data_x;
					info.m_data_y = m_game->m_entity_state.m_data_y;
					info.m_owner_type = m_game->m_entity_state.m_owner_type;
					info.m_npc_config_id = m_game->m_entity_state.m_npc_config_id;
					info.m_action = m_game->m_entity_state.m_action;
					info.m_direction = m_game->m_entity_state.m_dir;
					info.m_frame = m_game->m_entity_state.m_frame;
					info.m_name = m_game->m_entity_state.m_name;
					info.m_appearance = m_game->m_entity_state.m_appearance;
					info.m_status = m_game->m_entity_state.m_status;
					info.m_type = (m_game->m_entity_state.is_player()) ?
						FocusedObjectType::Player : FocusedObjectType::NPC;
					CursorTarget::test_object(bounds, info, iy, res_msy);

					if (m_game->m_entity_state.m_object_id == m_game->m_player->m_player_object_id)
					{
						// Camera is now updated in on_render() before drawing, so we don't need to update it here
						// This ensures viewport and entity position use the same motion offset
						m_game->m_player_rect = m_game->m_body_rect;
						is_player_drawed = true;
					}
				}
			}

			// Bounds check for tile array access (752x752); the cell's object was translated when the map was read (HH-0609)
			const std::uint16_t object_id = (indexX >= 0 && indexX < 752 && indexY >= 0 && indexY < 752)
				? m_game->m_map_data->m_tile[indexX][indexY].m_object : 0;
			if (const hb::client::world_object* object = hb::client::world_art::get().object(object_id))
			{
				// The lights below still key on the map file's pair
				const short obj_spr = object->map_sheet;
				const short obj_spr_frame = object->map_frame;
				hb::shared::sprite::ISprite& object_sprite = *m_game->m_tile_spr[object->slot];
				const int detail_level = config_manager::get().get_detail_level();
				if (!object->is_tree)
				{
					// Shadows come from object_shadows.json (d-141); grass and flowers wait for their detail level
					hb::client::draw_object_shadow(*m_game, object_id, ix - 16, iy - 16, false);
					if (detail_level >= object->min_detail)
						object_sprite.draw(ix - 16, iy - 16, object->frame);

					switch (obj_spr) {
					case 223:
						if (obj_spr_frame == 4)
						{
							if (weather_manager::get().is_night())
							{
								// Lamp fixture lights (the actual light sources on the lamp)
								m_game->m_effect_sprites[hb::client::effect_sprite::ground_light]->draw(ix + 2, iy - 147, 0,hb::shared::sprite::DrawParams::additive_colored(255, 230, 180, 0.8f));
								m_game->m_effect_sprites[hb::client::effect_sprite::ground_light]->draw(ix + 16, iy - 94, 0,hb::shared::sprite::DrawParams::additive_colored(255, 230, 180, 0.8f));
								m_game->m_effect_sprites[hb::client::effect_sprite::ground_light]->draw(ix - 19, iy - 126, 0,hb::shared::sprite::DrawParams::additive_colored(255, 230, 180, 0.8f));
							}
						}
						break;

					case 370: // nuit
						if (((time - m_env_effect_time) > 400) && (obj_spr_frame == 9) && (weather_manager::get().is_night())) m_game->m_effect_manager->add_effect(EffectType::MS_CRUSADE_CASTING, m_game->m_Camera.get_x() + ix - 16 + 30, m_game->m_Camera.get_y() + iy - 16 - 334, 0, 0, 0, 0);
						if (((time - m_env_effect_time) > 400) && (obj_spr_frame == 11) && (weather_manager::get().is_night())) m_game->m_effect_manager->add_effect(EffectType::MS_CRUSADE_CASTING, m_game->m_Camera.get_x() + ix - 16 + 17, m_game->m_Camera.get_y() + iy - 16 - 300, 0, 0, 0, 0);
						break;

					case 374: // nuit
						if (((time - m_env_effect_time) > 400) && (obj_spr_frame == 2) && (weather_manager::get().is_night())) m_game->m_effect_manager->add_effect(EffectType::MS_CRUSADE_CASTING, m_game->m_Camera.get_x() + ix - 7, m_game->m_Camera.get_y() + iy - 122, 0, 0, 0, 0);
						if (((time - m_env_effect_time) > 400) && (obj_spr_frame == 6) && (weather_manager::get().is_night())) m_game->m_effect_manager->add_effect(EffectType::MS_CRUSADE_CASTING, m_game->m_Camera.get_x() + ix - 14, m_game->m_Camera.get_y() + iy - 321, 0, 0, 0, 0);
						if (((time - m_env_effect_time) > 400) && (obj_spr_frame == 7) && (weather_manager::get().is_night())) m_game->m_effect_manager->add_effect(EffectType::MS_CRUSADE_CASTING, m_game->m_Camera.get_x() + ix + 7, m_game->m_Camera.get_y() + iy - 356, 0, 0, 0, 0);
						break;

					case 376: // nuit
						if (((time - m_env_effect_time) > 400) && (obj_spr_frame == 12) && (weather_manager::get().is_night())) {
							m_game->m_effect_manager->add_effect(EffectType::MS_CRUSADE_CASTING, m_game->m_Camera.get_x() + ix - 16, m_game->m_Camera.get_y() + iy - 346, 0, 0, 0, 0);
							m_game->m_effect_manager->add_effect(EffectType::MS_CRUSADE_CASTING, m_game->m_Camera.get_x() + ix + 11, m_game->m_Camera.get_y() + iy - 308, 0, 0, 0, 0);
						}
						break;

					case 378: // nuit
						if (((time - m_env_effect_time) > 400) && (obj_spr_frame == 11) && (weather_manager::get().is_night())) m_game->m_effect_manager->add_effect(EffectType::MS_CRUSADE_CASTING, m_game->m_Camera.get_x() + ix, m_game->m_Camera.get_y() + iy - 91, 0, 0, 0, 0);
						break;

					case 382: // nuit
						if (((time - m_env_effect_time) > 400) && (obj_spr_frame == 9) && (weather_manager::get().is_night())) {
							m_game->m_effect_manager->add_effect(EffectType::MS_CRUSADE_CASTING, m_game->m_Camera.get_x() + ix + 73, m_game->m_Camera.get_y() + iy - 264, 0, 0, 0, 0);
							m_game->m_effect_manager->add_effect(EffectType::MS_CRUSADE_CASTING, m_game->m_Camera.get_x() + ix + 23, m_game->m_Camera.get_y() + iy - 228, 0, 0, 0, 0);
						}
						break;

					case 429:
						if (((time - m_env_effect_time) > 400) && (obj_spr_frame == 2)) m_game->m_effect_manager->add_effect(EffectType::MS_CRUSADE_CASTING, m_game->m_Camera.get_x() + ix - 15, m_game->m_Camera.get_y() + iy - 224, 0, 0, 0, 0);
						break;
					}
				}
				else // trees: a stand-in at detail level 0; the shadow lighter and the tree averaged while it covers the player
				{
					object_sprite.CalculateBounds(ix - 16, iy - 16, object->frame);
					const hb::client::world_object* stand_in = hb::client::world_art::get().object(object->low_detail);
					if (detail_level == 0 && stand_in != nullptr)
					{
						m_game->m_tile_spr[stand_in->slot]->draw(ix - 16, iy - 16, stand_in->frame);
					}
					else
					{
						const hb::shared::sprite::BoundRect bounds = object_sprite.GetBoundRect();
						const bool covers_player = object->fade_over_player && is_player_drawed && detail_level >= 2
							&& bounds.top <= m_game->m_player_rect.Top() && bounds.bottom >= m_game->m_player_rect.Bottom()
							&& bounds.left <= m_game->m_player_rect.Left() && bounds.right >= m_game->m_player_rect.Right();
						hb::client::draw_object_shadow(*m_game, object_id, ix - 16, iy - 16, covers_player);
						object_sprite.draw(ix - 16, iy - 16, object->frame,
							covers_player ? hb::shared::sprite::DrawParams::average() : hb::shared::sprite::DrawParams{});
						if (m_is_xmas == true)
						{
							if (weather_manager::get().is_night())
							{
								if (xmas_tree_bulb_delay < 0 || xmas_tree_bulb_delay > idelay + 1) xmas_tree_bulb_delay = 0;
								if (xmas_tree_bulb_delay > idelay)
								{
									for (int i = 0; i < 100; i++) {
										ix1[i] = 1 * (rand() % 400) - 200;
										iy2[i] = -1 * (rand() % 300);
									}
									xmas_tree_bulb_delay = 0;
								}
								else xmas_tree_bulb_delay++;

								for (int j = 0; j < 100; j++)
								{
									if (object_sprite.CheckCollision(ix - 16, iy - 16, object->frame, ix + ix1[j], iy + iy2[j]))
									{
										m_game->m_effect_sprites[hb::client::effect_sprite::christmas_bulbs[j % 6]]->draw(ix + ix1[j], iy + iy2[j], (xmas_tree_bulb_delay >> 2), hb::shared::sprite::DrawParams::additive());
									}
								}
							}
						}
					}
				}
			}

			if ((ret == true) && (dynamic_object != 0))
			{
				switch (dynamic_object) {
				case dynamic_object::PCloudBegin:	// 10
					if (dynamic_object_frame >= 0)
						m_game->m_effect_sprites[hb::client::effect_sprite::poison_cloud_begin]->draw(ix + (rand() % 2), iy + (rand() % 2), dynamic_object_frame,hb::shared::sprite::DrawParams::additive_no_color_key(0.5f));
					break;

				case dynamic_object::PCloudLoop:		// 11
					m_game->m_effect_sprites[hb::client::effect_sprite::poison_cloud_loop]->draw(ix + (rand() % 2), iy + (rand() % 2), dynamic_object_frame,hb::shared::sprite::DrawParams::additive_no_color_key(0.5f));
					break;

				case dynamic_object::PCloudEnd:		// 12
					m_game->m_effect_sprites[hb::client::effect_sprite::poison_cloud_end]->draw(ix + (rand() % 2), iy + (rand() % 2), dynamic_object_frame,hb::shared::sprite::DrawParams::additive_no_color_key(0.5f));
					break;

				case dynamic_object::IceStorm:		// 8
					dvalue = (rand() % 5) * (-1);
					m_game->m_effect_sprites[hb::client::effect_sprite::ground_light]->draw(ix, iy, 0,hb::shared::sprite::DrawParams::additive_tinted(dvalue, dvalue, dvalue));
					m_game->m_effect_sprites[hb::client::effect_sprite::ice_storm_whirl]->draw(ix, iy, dynamic_object_frame, hb::shared::sprite::DrawParams::additive_no_color_key(0.7f));
					break;

				case dynamic_object::Fire:			// 1
				case dynamic_object::Fire3:			// 14
					switch (rand() % 3) {
					case 0: m_game->m_effect_sprites[hb::client::effect_sprite::ground_light]->draw(ix, iy, 0,hb::shared::sprite::DrawParams::additive_no_color_key(0.25f)); break;
					case 1: m_game->m_effect_sprites[hb::client::effect_sprite::ground_light]->draw(ix, iy, 0,hb::shared::sprite::DrawParams::additive_no_color_key(0.5f)); break;
					case 2: m_game->m_effect_sprites[hb::client::effect_sprite::ground_light]->draw(ix, iy, 0,hb::shared::sprite::DrawParams::additive_no_color_key(0.7f)); break;
					}
					m_game->m_effect_sprites[hb::client::effect_sprite::fire_field]->draw(ix, iy, dynamic_object_frame / 3, hb::shared::sprite::DrawParams::additive_no_color_key(0.7f));
					break;

				case dynamic_object::Fire2:			// 13
					switch (rand() % 3) {
					case 0: m_game->m_effect_sprites[hb::client::effect_sprite::ground_light]->draw(ix, iy, 0,hb::shared::sprite::DrawParams::additive_no_color_key(0.25f)); break;
					case 1: m_game->m_effect_sprites[hb::client::effect_sprite::ground_light]->draw(ix, iy, 0,hb::shared::sprite::DrawParams::additive_no_color_key(0.5f)); break;
					case 2: m_game->m_effect_sprites[hb::client::effect_sprite::ground_light]->draw(ix, iy, 0,hb::shared::sprite::DrawParams::additive_no_color_key(0.7f)); break;
					}
					break;

				case dynamic_object::Fish:			// 2
				{
					direction tmp_d_odir;
					char tmp_d_oframe;
					tmp_d_odir = CMisc::calc_direction(dynamic_object_data1, dynamic_object_data2, dynamic_object_data1 + dynamic_object_data3, dynamic_object_data2 + dynamic_object_data4);
					tmp_d_oframe = ((tmp_d_odir - 1) * 4) + (rand() % 4);
					m_game->m_sprite[ItemDynamicPivotPoint + 0]->draw(ix + dynamic_object_data1, iy + dynamic_object_data2, tmp_d_oframe, hb::shared::sprite::DrawParams::average());
				}
				break;

				case dynamic_object::Mineral1:		// 4
					if (config_manager::get().get_detail_level() != 0) m_game->m_sprite[ItemDynamicPivotPoint + 1]->draw(ix, iy, 0, hb::shared::sprite::DrawParams::shadow());
					m_game->m_sprite[ItemDynamicPivotPoint + 1]->draw(ix, iy, 0);
					CursorTarget::test_dynamic_object(m_game->m_sprite[ItemDynamicPivotPoint + 1]->GetBoundRect(), indexX, indexY, res_msy);
					break;

				case dynamic_object::Mineral2:		// 5
					if (config_manager::get().get_detail_level() != 0) m_game->m_sprite[ItemDynamicPivotPoint + 1]->draw(ix, iy, 1, hb::shared::sprite::DrawParams::shadow());
					m_game->m_sprite[ItemDynamicPivotPoint + 1]->draw(ix, iy, 1);
					CursorTarget::test_dynamic_object(m_game->m_sprite[ItemDynamicPivotPoint + 1]->GetBoundRect(), indexX, indexY, res_msy);
					break;

				case dynamic_object::Spike:			// 9
					m_game->m_effect_sprites[hb::client::effect_sprite::spike_field]->draw(ix, iy, dynamic_object_frame, hb::shared::sprite::DrawParams::additive_no_color_key(0.7f));
					break;

				case dynamic_object::AresdenFlag1:  // 6
					m_game->m_sprite[ItemDynamicPivotPoint + 2]->draw(ix, iy, dynamic_object_frame);
					break;

				case dynamic_object::ElvineFlag1: // 7
					m_game->m_sprite[ItemDynamicPivotPoint + 2]->draw(ix, iy, dynamic_object_frame);
					break;
				}
			}
		}
	}

	if ((time - m_env_effect_time) > 400) m_env_effect_time = time;

	EntityRelationship focusRelationship = CursorTarget::has_focused_object() ? CursorTarget::GetFocusStatus().relationship : EntityRelationship::Neutral;
	CursorTarget::end_frame(focusRelationship, m_point_command_type, m_game->m_player->m_Controller.is_command_available(), m_is_get_pointing_mode);

	m_game->m_mcx = CursorTarget::get_focused_map_x();
	m_game->m_mcy = CursorTarget::get_focused_map_y();
	m_game->m_mc_name = CursorTarget::get_focused_name();

	if (CursorTarget::has_focused_object())
	{
		short focusSX, focusSY;
		uint16_t focusObjID;
		short focusOwnerType, focusNpcConfigId;
		char focusAction, focusFrame;
		direction focusDir;
		hb::shared::entity::PlayerAppearance focusAppearance;
		hb::shared::entity::PlayerStatus focusStatus;
		short focusDataX, focusDataY;

		if (CursorTarget::get_focus_highlight_data(focusSX, focusSY, focusObjID, focusOwnerType,
			focusNpcConfigId, focusAction, focusDir, focusFrame, focusAppearance,
			focusStatus, focusDataX, focusDataY))
		{
			m_game->m_entity_state.m_object_id = focusObjID;
			m_game->m_entity_state.m_owner_type = focusOwnerType;
			m_game->m_entity_state.m_npc_config_id = focusNpcConfigId;
			m_game->m_entity_state.m_action = focusAction;
			m_game->m_entity_state.m_frame = focusFrame;
			m_game->m_entity_state.m_dir = focusDir;
			m_game->m_entity_state.m_appearance = focusAppearance;
			m_game->m_entity_state.m_status = focusStatus;
			m_game->m_entity_state.m_data_x = focusDataX;
			m_game->m_entity_state.m_data_y = focusDataY;
			m_game->m_entity_state.set_name(CursorTarget::get_focused_name());

			if ((focusAction != ObjectDead) && (focusFrame < 0)) {
			} else {
				// A corpse never moves: the tile's motion belongs to whoever stands on it
				place_entity_draws((focusAction == ObjectDead) ? -1 : focusDataX, focusDataY);
				const auto* handler = hb::client::action::find_handler(focusAction);
				if (focusAction == ObjectDead) {
					draw_object_on_dead(m_game->m_mcx, m_game->m_mcy, focusSX, focusSY, true, time);
				}
				else if (handler != nullptr && handler->draws_focus) {
					// A walking NPC other than these draws its focus walk from frame*2
					if (focusAction == Type::Move) {
						switch (focusOwnerType) {
						case 1:
						case 2:
						case 3: // Human M
						case 4:
						case 5:
						case 6: // Human F

						case hb::shared::owner::Troll: // Troll.
						case hb::shared::owner::Ogre: // Ogre
						case hb::shared::owner::Liche: // Liche
						case hb::shared::owner::Demon: // DD
						case hb::shared::owner::Unicorn: // Uni
						case hb::shared::owner::WereWolf: // WW
						case hb::shared::owner::LightWarBeetle: // LWB
						case hb::shared::owner::GodsHandKnight: // GHK
						case hb::shared::owner::GodsHandKnightCK: // GHKABS
						case hb::shared::owner::TempleKnight: // TK
						case hb::shared::owner::BattleGolem: // BG
						case hb::shared::owner::Stalker: // SK
						case hb::shared::owner::HellClaw: // HC
						case hb::shared::owner::TigerWorm: // TW
						case hb::shared::owner::Catapult: // CP
						case hb::shared::owner::Gargoyle: // GG
						case hb::shared::owner::Beholder: // BB
						case hb::shared::owner::DarkElf: // DE
						case hb::shared::owner::Bunny: // Rabbit
						case hb::shared::owner::Cat: // Cat
						case hb::shared::owner::GiantFrog: // Frog
						case hb::shared::owner::MountainGiant: // MG
						case hb::shared::owner::Ettin: // Ettin
						case hb::shared::owner::CannibalPlant: // Plant
						case hb::shared::owner::Rudolph: // Rudolph
						case hb::shared::owner::DireBoar: // DireBoar
						case hb::shared::owner::Frost: // Frost
						case hb::shared::owner::IceGolem: // Ice-Golem
						case hb::shared::owner::Wyvern: // Wyvern
						case hb::shared::owner::Dragon: // Dragon..........Ajouts par Snoopy
						case hb::shared::owner::Centaur: // Centaur
						case hb::shared::owner::ClawTurtle: // ClawTurtle
						case hb::shared::owner::FireWyvern: // FireWyvern
						case hb::shared::owner::GiantCrayfish: // GiantCrayfish
						case hb::shared::owner::GiLizard: // Gi Lizard
						case hb::shared::owner::GiTree: // Gi Tree
						case hb::shared::owner::MasterOrc: // Master Orc
						case hb::shared::owner::Minaus: // Minaus
						case hb::shared::owner::Nizie: // Nizie
						case hb::shared::owner::Tentocle: // Tentocle
						case hb::shared::owner::Abaddon: // Abaddon
						case hb::shared::owner::Sorceress: // Sorceress
						case hb::shared::owner::ATK: // ATK
						case hb::shared::owner::MasterElf: // MasterElf
						case hb::shared::owner::DSK: // DSK
						case hb::shared::owner::HBT: // HBT
						case hb::shared::owner::CT: // CT
						case hb::shared::owner::Barbarian: // Barbarian
						case hb::shared::owner::AGC: // AGC
						case hb::shared::owner::Gate: // Gate
							break;

						default: // 10..27
							m_game->m_entity_state.m_frame = m_game->m_entity_state.m_frame * 2;
							break;
						}
					}
					draw_object_for(*handler, m_game->m_mcx, m_game->m_mcy, focusSX, focusSY, true, time);
				}
				place_entity_draws(-1, 0);
			}
		}
	}

	// Ground item name: built here, drawn in the screen-pass tooltip layer by on_render
	if (item_selected_id != 0) {
		auto itemInfo = item_name_formatter::get().format(item_selected_id, item_selected);

		bool has_prefix = item_selected.prefix_type != 0;
		const auto dye = m_game->m_color_palette.find(item_selected.item_color);
		if (has_prefix && dye)
		{
			m_ground_item_tooltip.add_line(itemInfo.name, {dye->r, dye->g, dye->b, 255});
		}
		else if (itemInfo.is_special)
			m_ground_item_tooltip.add_line(itemInfo.name, GameColors::UIItemName_Special);
		else
			m_ground_item_tooltip.add_line(itemInfo.name, GameColors::UIWhite);
	}
}

void Screen_OnGame::draw_background(short div_x, short mod_x, short div_y, short mod_y)
{
	if (div_x < 0 || div_y < 0) return;

	constexpr int TILE_SIZE = 32;
	const int visibleTilesX = (LOGICAL_WIDTH() / TILE_SIZE) + 2;   // +2 for partial tiles on edges
	const int visibleTilesY = (LOGICAL_HEIGHT() / TILE_SIZE) + 2;

	const short pivotX = m_game->m_map_data->m_pivot_x;
	const short pivotY = m_game->m_map_data->m_pivot_y;

	// Queue every visible tile into the renderer's tile batch (one draw call per sheet), rebuilt each frame: the sheet
	// is looked up per cell, so holiday swaps apply. Ground frames fill exactly their cell, so the batch's sheet
	// order is safe (checked over every map's ground cells, HH-0239).
	hb::shared::render::IRenderer& renderer = *m_game->m_Renderer;
	for (int tileY = 0; tileY < visibleTilesY; tileY++)
	{
		int indexY = div_y + pivotY + tileY;
		int iy = tileY * TILE_SIZE - mod_y;

		for (int tileX = 0; tileX < visibleTilesX; tileX++)
		{
			int indexX = div_x + pivotX + tileX;
			int ix = tileX * TILE_SIZE - mod_x;

			if (indexX >= 0 && indexX < 752 && indexY >= 0 && indexY < 752)
			{
				const CTileSpr& cell = m_game->m_map_data->m_tile[indexX][indexY];
				renderer.draw_tile(*m_game->m_tile_spr[cell.m_ground_slot], ix - 16, iy - 16, cell.m_ground_frame);
			}
		}
	}
	renderer.flush_tile_batch();

	if (m_is_crusade_mode)
	{
		if (m_game->m_player->m_construct_loc_x != -1) hb::client::draw_new_dialog_box(m_game, InterfaceNdCrusade, m_game->m_player->m_construct_loc_x * 32 - m_game->m_Camera.get_x(), m_game->m_player->m_construct_loc_y * 32 - m_game->m_Camera.get_y(), 41);
		if (teleport_manager::get().get_loc_x() != -1) hb::client::draw_new_dialog_box(m_game, InterfaceNdCrusade, teleport_manager::get().get_loc_x() * 32 - m_game->m_Camera.get_x(), teleport_manager::get().get_loc_y() * 32 - m_game->m_Camera.get_y(), 42);
	}
}

namespace hb::client
{
	void set_top_msg(CGame* game, std::string_view string, unsigned char last_sec,
		std::optional<std::uint32_t> received_at)
	{
		auto* screen = game->on_game();
		if (screen == nullptr) return;

		screen->m_top_msg = string;
		screen->m_top_msg_last_sec = last_sec;
		screen->m_top_msg_time = received_at ? *received_at : GameClock::get_time_ms();
		++screen->m_top_msg_generation;
	}
}

void Screen_OnGame::draw_top_msg()
{
	if (m_top_msg.size() == 0) return;
	m_game->m_Renderer->draw_rect_filled_to_edges(0, 0, LOGICAL_MAX_X(), 30, hb::shared::render::Color::Black(128));

	if ((((GameClock::get_time_ms() - m_top_msg_time) / 250) % 2) == 0)
		hb::shared::text::draw_text_aligned(GameFont::Default, 0, 10, LOGICAL_MAX_X(), 15, m_top_msg.c_str(), hb::shared::text::TextStyle::from_color(GameColors::UITopMsgYellow), hb::shared::text::Align::TopCenter);

	if (GameClock::get_time_ms() > (m_top_msg_last_sec * 1000 + m_top_msg_time)) {
		m_top_msg.clear();
	}
}


void Screen_OnGame::draw_character_body(CGame& game, short sX, short sY, short type)
{
	if (type <= 3)
	{
		game.m_sprite[ItemEquipPivotPoint + 0]->draw(sX, sY, type - 1);
		game.m_sprite[ItemEquipPivotPoint + 18]->draw(sX, sY, game.m_entity_state.m_appearance.hair_style, game.m_color_palette.tint(game.m_entity_state.m_appearance.hair_color));

		game.m_sprite[ItemEquipPivotPoint + 19]->draw(sX, sY, game.m_entity_state.m_appearance.underwear_type);
	}
	else
	{
		game.m_sprite[ItemEquipPivotPoint + 40]->draw(sX, sY, type - 4);
		game.m_sprite[ItemEquipPivotPoint + 18 + 40]->draw(sX, sY, game.m_entity_state.m_appearance.hair_style, game.m_color_palette.tint(game.m_entity_state.m_appearance.hair_color));
		game.m_sprite[ItemEquipPivotPoint + 19 + 40]->draw(sX, sY, game.m_entity_state.m_appearance.underwear_type);
	}
}

void Screen_OnGame::draw_object_foe(int ix, int iy, int frame)
{
	if (IsHostile(m_game->m_entity_state.m_status.relationship)) // red crusade circle
	{
		if (frame <= 4) m_game->m_effect_sprites[hb::client::effect_sprite::foe_circle]->draw(ix, iy, frame, hb::shared::sprite::DrawParams::additive());
	}
}

void Screen_OnGame::draw_npc_name(short screen_x, short screen_y, short owner_type, const hb::shared::entity::PlayerStatus& status, short npc_config_id)
{
	std::string text, text2;

	const auto npc_name = [&] { return hb::client::get_npc_config_name_by_id(m_game, npc_config_id); };

	// Crop subtypes override the base "Crop" name from config
	if (owner_type == hb::shared::owner::Crops) {
		const int subtype = m_game->m_entity_state.m_appearance.sub_type;
		switch (subtype)
		{
		case 1: text = hb::client::tr("ui.nameplate.crop.watermelon"); break;
		case 2: text = hb::client::tr("ui.nameplate.crop.pumpkin"); break;
		case 3: text = hb::client::tr("ui.nameplate.crop.garlic"); break;
		case 4: text = hb::client::tr("ui.nameplate.crop.barley"); break;
		case 5: text = hb::client::tr("ui.nameplate.crop.carrot"); break;
		case 6: text = hb::client::tr("ui.nameplate.crop.radish"); break;
		case 7: text = hb::client::tr("ui.nameplate.crop.corn"); break;
		case 8: text = hb::client::tr("ui.nameplate.crop.chinese_bell_flower"); break;
		case 9: text = hb::client::tr("ui.nameplate.crop.melone"); break;
		case 10: text = hb::client::tr("ui.nameplate.crop.tomato"); break;
		case 11: text = hb::client::tr("ui.nameplate.crop.grapes"); break;
		case 12: text = hb::client::tr("ui.nameplate.crop.blue_grape"); break;
		case 13: text = hb::client::tr("ui.nameplate.crop.mushroom"); break;
		case 14: text = hb::client::tr("ui.nameplate.crop.ginseng"); break;
		default: text = npc_name(); break;
		}
	}
	else if ((owner_type == hb::shared::owner::ArrowGuardTower || owner_type == hb::shared::owner::CannonGuardTower ||
		owner_type == hb::shared::owner::ManaCollector || owner_type == hb::shared::owner::Detector) &&
		m_game->m_entity_state.m_appearance.HasNpcSpecialState()) {
		text = hb::client::tr("ui.nameplate.structure_kit", {{"name", npc_name()}});
	}
	else {
		text = npc_name();
	}
	if (status.berserk) text = hb::client::tr("ui.nameplate.berserked", {{"name", text}});
	if (status.frozen) text = hb::client::tr("ui.nameplate.frozen", {{"name", text}});
	queue_name_line(screen_x, screen_y, 0, text, hb::shared::text::TextStyle::with_shadow(GameColors::UIWhite));
	if (m_game->m_player->m_is_confusion || (m_ilusion_owner_h != 0))
	{
		queue_name_line(screen_x, screen_y, 14, hb::client::tr("ui.nameplate.relationship.unknown"), hb::shared::text::TextStyle::with_shadow(GameColors::UIDisabled));
	}
	else
	{
		if (IsHostile(status.relationship))
			queue_name_line(screen_x, screen_y, 14, hb::client::tr("ui.nameplate.relationship.enemy"), hb::shared::text::TextStyle::with_shadow(GameColors::UIRed));
		else if (IsFriendly(status.relationship))
			queue_name_line(screen_x, screen_y, 14, hb::client::tr("ui.nameplate.relationship.friendly"), hb::shared::text::TextStyle::with_shadow(GameColors::FriendlyNamePlate));
		else
			queue_name_line(screen_x, screen_y, 14, hb::client::tr("ui.nameplate.relationship.neutral"), hb::shared::text::TextStyle::with_shadow(GameColors::NeutralNamePlate));
	}
	switch (status.angel_percent) {
	case 0: break;
	case 1: text2 = hb::client::tr("ui.nameplate.effect.clairvoyant"); break;
	case 2: text2 = hb::client::tr("ui.nameplate.effect.magic_protection_destruction"); break;
	case 3: text2 = hb::client::tr("ui.nameplate.effect.anti_physical_damage"); break;
	case 4: text2 = hb::client::tr("ui.nameplate.effect.anti_magic_damage"); break;
	case 5: text2 = hb::client::tr("ui.nameplate.effect.poisonous"); break;
	case 6: text2 = hb::client::tr("ui.nameplate.effect.critical_poisonous"); break;
	case 7: text2 = hb::client::tr("ui.nameplate.effect.explosive"); break;
	case 8: text2 = hb::client::tr("ui.nameplate.effect.critical_explosive"); break;
	}
	queue_name_line(screen_x, screen_y, 28, std::move(text2), hb::shared::text::TextStyle::with_shadow(GameColors::MonsterStatusEffect));

	// centu: no muestra la barra de hp de algunos npc
	switch (owner_type) {
	case hb::shared::owner::ShopKeeper:
	case hb::shared::owner::Gandalf:
	case hb::shared::owner::Howard:
	case hb::shared::owner::Tom:
	case hb::shared::owner::William:
	case hb::shared::owner::Kennedy:
	case hb::shared::owner::ManaStone:
	case hb::shared::owner::Bunny:
	case hb::shared::owner::Cat:
	case hb::shared::owner::McGaffin:
	case hb::shared::owner::Perry:
	case hb::shared::owner::Devlin:
	case hb::shared::owner::Crops:
	{
		switch (m_game->m_entity_state.m_appearance.sub_type) {
		case 1:
		case 2:
		case 3:
		case 4:
		case 5:
		case 6:
		case 7:
		case 8:
		case 9:
		case hb::shared::owner::Slime:
		case hb::shared::owner::Skeleton:
		case hb::shared::owner::StoneGolem:
		case hb::shared::owner::Cyclops:
		case hb::shared::owner::OrcMage:
		default:
			break;
		}
	}
	case hb::shared::owner::Gail:
		break;
	default:
		break;
	}
}

void Screen_OnGame::draw_object_name(short screen_x, short screen_y, std::string_view name, const hb::shared::entity::PlayerStatus& status, uint16_t object_id)
{
	std::string text, text2;
	uint8_t red = 0, green = 0, blue = 0;
	int y_offset = 0;
	bool is_pk = false, is_citizen = false, is_aresden = false, is_hunter = false;
	auto relationship = status.relationship;
	if (IsHostile(relationship))
	{
		red = 255; green = 0; blue = 0;
	}
	else if (IsFriendly(relationship))
	{
		red = 30; green = 200; blue = 30;
	}
	else
	{
		red = 50; green = 50; blue = 255;
	}

	if (m_ilusion_owner_h == 0)
	{
		if (m_is_crusade_mode == false) text = name;
		else
		{
			if (!hb::shared::object_id::is_player_id(m_game->m_entity_state.m_object_id)) text = hb::client::server_text::text("npc.barbarian.name");
			else
			{
				if (relationship == EntityRelationship::Enemy) text = std::format("{}", m_game->m_entity_state.m_object_id);
				else text = name;
			}
		}
		if (m_party_status != 0)
		{
			if (get_dialog_box_manager().get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->is_party_member(name))
				text = hb::client::tr("ui.nameplate.party_member", {{"name", text}});
		}
	}
	else text = hb::client::tr("ui.nameplate.illusion_mask");

	if (status.berserk) text = hb::client::tr("ui.nameplate.berserked", {{"name", text}});
	if (status.frozen) text = hb::client::tr("ui.nameplate.frozen", {{"name", text}});

	queue_name_line(screen_x, screen_y, 0, text, hb::shared::text::TextStyle::with_shadow(GameColors::UIWhite));

	if (object_id == m_game->m_player->m_player_object_id)
	{
		if (m_game->m_player->m_pk_count != 0)
		{
			is_pk = true;
			red = 255; green = 0; blue = 0;
		}
		else
		{
			is_pk = false;
			red = 30; green = 200; blue = 30;
		}
		is_citizen = m_game->m_player->m_citizen;
		is_aresden = m_game->m_player->m_aresden;
		is_hunter = m_game->m_player->m_hunter;
	}
	else
	{
		// CLEROTH crash fix (status): other entities read their own status, not the player's
		is_pk = status.pk;
		is_citizen = status.citizen;
		is_aresden = status.aresden;
		is_hunter = status.hunter;
	}

	if (is_citizen == false)
	{
		text = hb::client::tr("ui.citizenship.traveller");
		red = GameColors::NeutralNamePlate.r;
		green = GameColors::NeutralNamePlate.g;
		blue = GameColors::NeutralNamePlate.b;
	}
	else
	{
		if (is_aresden)
		{
			if (is_hunter == true) text = hb::client::tr("ui.citizenship.aresden_civilian");
			else text = hb::client::tr("ui.citizenship.aresden_combatant");
		}
		else
		{
			if (is_hunter == true) text = hb::client::tr("ui.citizenship.elvine_civilian");
			else text = hb::client::tr("ui.citizenship.elvine_combatant");
		}
	}
	if (is_pk == true)
	{
		if (is_citizen == false) text = hb::client::tr("ui.citizenship.criminal");
		else
		{
			if (is_aresden) text = hb::client::tr("ui.citizenship.aresden_criminal");
			else text = hb::client::tr("ui.citizenship.elvine_criminal");
		}
	}
	queue_name_line(screen_x, screen_y, 14 + y_offset, std::move(text), hb::shared::text::TextStyle::with_shadow(hb::shared::render::Color(red, green, blue)));
}

void Screen_OnGame::queue_name_line(short screen_x, short screen_y, int line_y, std::string text, const hb::shared::text::TextStyle& style)
{
	if (text.empty()) return;
	m_world_overlay.add_text(GameFont::Default, {screen_x, screen_y}, {0, line_y}, std::move(text), style);
}

void Screen_OnGame::draw_angel(int sprite, short sX, short sY, char frame, uint32_t time)
{
	if (m_game->m_entity_state.m_status.invisibility)
	{
		if (m_game->m_entity_state.m_status.angel_str)
			m_game->m_sprite[TutelaryAngelsPivotPoint + sprite]->draw(sX, sY, frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f));  //AngelicPendant(STR)
		else if (m_game->m_entity_state.m_status.angel_dex)
			m_game->m_sprite[TutelaryAngelsPivotPoint + (50 * 1) + sprite]->draw(sX, sY, frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f)); //AngelicPendant(DEX)
		else if (m_game->m_entity_state.m_status.angel_int)
			m_game->m_sprite[TutelaryAngelsPivotPoint + (50 * 2) + sprite]->draw(sX, sY - 15, frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f));//AngelicPendant(INT)
		else if (m_game->m_entity_state.m_status.angel_mag)
			m_game->m_sprite[TutelaryAngelsPivotPoint + (50 * 3) + sprite]->draw(sX, sY - 15, frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f));//AngelicPendant(MAG)
	}
	else
	{
		if (m_game->m_entity_state.m_status.angel_str)
			m_game->m_sprite[TutelaryAngelsPivotPoint + sprite]->draw(sX, sY, frame);  //AngelicPendant(STR)
		else if (m_game->m_entity_state.m_status.angel_dex)
			m_game->m_sprite[TutelaryAngelsPivotPoint + (50 * 1) + sprite]->draw(sX, sY, frame); //AngelicPendant(DEX)
		else if (m_game->m_entity_state.m_status.angel_int)
			m_game->m_sprite[TutelaryAngelsPivotPoint + (50 * 2) + sprite]->draw(sX, sY - 15, frame);//AngelicPendant(INT)
		else if (m_game->m_entity_state.m_status.angel_mag)
			m_game->m_sprite[TutelaryAngelsPivotPoint + (50 * 3) + sprite]->draw(sX, sY - 15, frame);//AngelicPendant(MAG)
	}
}

void Screen_OnGame::dk_glare(int weapon_color, int16_t weapon_item_id, int* weapon_glare)
{
	if (weapon_color != 9) return;
	if (weapon_item_id <= 0) return;
	if (weapon_item_id == 745) // Dark Knight Templar
	{
		*weapon_glare = 3;
	}
	else if (weapon_item_id == 746) // Dark Mage Templar
	{
		*weapon_glare = 2;
	}
}

void Screen_OnGame::abaddon_corpse(int sX, int sY, std::uint32_t seed)
{
	// Every roll comes from the corpse's own seed, so its lightning keeps its shape frame to frame instead of re-rolling
	std::mt19937 rng(seed);
	const auto roll = [&rng](int range) { return static_cast<int>(rng() % static_cast<std::uint32_t>(range)); };
	auto& weather = weather_manager::get();

	// The six main channels: their x offset and end y offset from the corpse; the side strands bend down past the first two
	struct channel
	{
		int x, end_y, strand_y;
	};
	constexpr channel channels[] = {{30, -10, 0}, {-20, -35, 0}, {-10, 30, 2}, {50, 35, 2}, {65, -5, 2}, {45, -50, 2}};
	for (const channel& c : channels)
	{
		const int ir = roll(20) - 10;
		const int x = sX + c.x;
		weather.draw_thunder_effect(x, 0, x, sY + c.end_y, ir, ir, 1, seed, bolt_kind::lightning_bolt);
		weather.draw_thunder_effect(x, 0, x, sY + c.end_y, ir + 2, ir + c.strand_y, 2, seed, bolt_kind::lightning_bolt);
		weather.draw_thunder_effect(x, 0, x, sY + c.end_y, ir - 2, ir + c.strand_y, 2, seed, bolt_kind::lightning_bolt);
	}

	for (int x = sX - 50; x <= sX + 100; x += roll(35))
	{
		for (int y = sY - 30; y <= sY + 50; y += roll(45))
		{
			const int ir = roll(20) - 10;
			weather.draw_thunder_effect(x, 0, x, y, ir, ir, 2, seed, bolt_kind::lightning_bolt);
		}
	}
}

