// screen_on_game.cpp: Main gameplay screen implementation

#include "screen_on_game.h"
#include "player_controller.h"
#include "build_flags.h"
#include "player.h"
#include "game.h"
#include "net_link.h"
#include "client_items.h"
#include "event_list_manager.h"
#include "text_input_manager.h"
#include "inventory_manager.h"
#include "shop_manager.h"
#include "build_item_manager.h"
#include "build_item.h"
#include "magic_casting_system.h"
#include "config_sync.h"
#include "item_sprite_metadata.h"
#include "game_mode_manager.h"
#include "common_types.h"
#include "performance_monitor.h"
#include "frame_trace.h"
#include "audio_manager.h"
#include "weather_manager.h"
#include "effect_sprites.h"
#include "chat_manager.h"
#include "item_name_formatter.h"
#include "item_durability.h"
#include "item_tooltip.h"
#include "item/magic_gem.h"
#include "config_manager.h"
#include "balance_constants.h"
#include "input.h"
#include "global_def.h"
#include "lan_eng.h"
#include "localization.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "spell_aoe.h"
#include "spectate_view.h"
#include "magic.h"
#include "dialog_box_item_drop_amount.h"
#include "dialog_box_party.h"
#include "dialog_box_sell_list.h"
#include "dialog_box_skill.h"
#include "dialog_box_exchange.h"
#include "dialog_box_npc_action_query.h"
#include "dialog_box_sys_menu.h"
#include "log.h"
#include "input_state_helper.h"
#ifdef TESTER_ONLY
#include "dialog_box_item_creator.h"
#endif // TESTER_ONLY
#include <chrono>
#include <string>
#include <memory>
#include <format>
#include <algorithm>
#include <cmath>
#include <charconv>
#include <climits>
#include <cstdlib>
#include "packet/shared_packets.h"
#include "packet_send_helpers.h"
#include "combat_system.h"
#include "teleport_manager.h"
#include "game_timer.h"
#include "ui_edges.h"



using namespace hb::shared::net;
namespace MouseButton = hb::shared::input::MouseButton;

using namespace hb::shared::action;

using namespace hb::shared::item;
using namespace hb::client::config;
using namespace hb::client::sprite_id;

std::unique_ptr<CPlayer> Screen_OnGame::s_player;

Screen_OnGame::Screen_OnGame(CGame* game)
    : IGameScreen(game)
    , m_player_renderer(*game)
    , m_npc_renderer(*game)
{
    m_player_renderer.set_screen(this);
    m_npc_renderer.set_screen(this);
}

void Screen_OnGame::create_player()
{
    s_player = std::make_unique<CPlayer>();
}

void Screen_OnGame::destroy_player()
{
    s_player.reset();
}

void Screen_OnGame::release_item_use()
{
    m_item_using_status = false;
    m_item_use_released_ms = GameClock::get_time_ms();
}

bool Screen_OnGame::item_use_ready() const
{
    return (GameClock::get_time_ms() - m_item_use_released_ms) >= item_use_interval_ms;
}

void Screen_OnGame::on_initialize()
{
    Screen_OnGame::create_player();
    m_game->m_player = s_player.get();
    combat_system::get().set_player(*s_player);

    reset_session();
    hb::client::spectate::reset();

    s_player->m_player_name = m_game->m_selected_char_name;
    s_player->m_level = m_game->m_selected_char_level;

    m_dialog_box_manager = std::make_unique<DialogBoxManager>(*m_game, *s_player);
    m_dialog_box_manager->initialize_dialog_boxes();

    // Reset dialog state that init_game_settings couldn't do (dialogs didn't exist yet)
    m_dialog_box_manager->get_dialog_as<DialogBox_Skill>(DialogBoxId::Skill)->m_is_down_skill_pending = false;
    m_dialog_box_manager->reset_all_for_map_change();
    m_dialog_box_manager->get_dialog_as<DialogBox_SellList>(DialogBoxId::SellList)->reset();
    m_dialog_box_manager->get_dialog_as<DialogBox_Party>(DialogBoxId::Party)->reset_members();
    // GuideMap is enabled in init_data_response_handler() after map data is loaded.
    // Enabling it here would render before m_map_size_x/y are set, causing div-by-zero.

    m_network_message_manager = std::make_unique<NetworkMessageManager>(m_game);

    register_hotkeys();

    m_guild_manager.set_game(m_game);
    m_fishing_manager.set_game(m_game);
    m_crafting_manager.set_game(m_game);
    m_quest_manager.set_game(m_game);

    m_time = GameClock::get_time_ms();
    m_game->m_fps_time = m_time;
    m_game->m_check_conn_time = m_time;
    m_game->m_check_spr_time = m_time;
    m_game->m_check_chat_time = m_time;
    m_dwPrevChatTime = 0;

    // Connect to the game server. The player and dialog boxes are ready to
    // handle any responses the server sends back. The link retries a failed connect without end, so Connecting
    // (whose Escape cancels it) stays up until the link is; connection_establish_handler then replaces it.
    hb::client::change_game_mode(m_game, GameMode::Connecting);
    hb::client::connect_to_game_server(m_game);
}

void Screen_OnGame::reset_session()
{
    m_game->m_check_connection_time = 0;
    m_game->m_Camera.reset();
    if (m_game->m_map_data) m_game->m_map_data->unload();

    std::fill(std::begin(m_game->m_config_retry), std::end(m_game->m_config_retry), CGame::ConfigRetryLevel::None);
    m_game->m_config_request_time = 0;
    m_game->m_init_data_ready = false;
    m_game->m_configs_ready = false;
    m_game->m_is_server_changing = false;

    m_game->m_restart_count = -1;
    m_game->m_restart_count_time = 0;
    m_game->m_map_message.clear();
    m_game->m_cur_location.clear();
    m_game->m_map_index = -1;
    m_game->m_monster_id = 0;
    m_game->m_monster_event_time = 0;
    m_game->m_illusion_mvt = false;
    m_game->m_damaged_time = 0;
    m_game->m_chat_msg.clear();
    m_game->m_backup_chat_msg.clear();
    m_game->m_ex_id.clear();
    m_game->m_amount_string.clear();
    m_game->m_status_map_name.clear();
    m_game->m_gate_map_name.clear();
    m_game->m_comm_object_id = 0;
    m_game->m_contribution_price = 0;
    m_game->m_item_drop = false;
    m_game->m_item_drop_cnt = 0;
    std::fill(std::begin(m_game->m_item_drop_id), std::end(m_game->m_item_drop_id), short{ 0 });

    CursorTarget::reset_selection_click_time();

    m_game->m_net_lag_count = 0;
    m_game->m_latency_ms = -1;
    m_game->m_last_net_msg_id = 0;
    m_game->m_last_net_msg_time = 0;
    m_game->m_last_net_msg_size = 0;
    m_game->m_last_net_recv_time = 0;
    m_game->m_last_npc_event_time = 0;

    if (m_game->m_effect_manager) m_game->m_effect_manager->clear_all_effects();

    m_floating_text.clear_all();

    ChatManager::get().clear_messages();
    ChatManager::get().clear_whispers();
    event_list_manager::get().clear();
    weather_manager::get().reset_session();
    inventory_manager::get().reset_session();
    shop_manager::get().reset_session();
    build_item_manager::get().reset_session();
    magic_casting_system::get().reset_session();
    combat_system::get().reset_session();

    m_game->m_force_disconn = false;

    CursorTarget::clear_selection();
    CursorTarget::set_cursor_status(CursorStatus::Null);

    teleport_manager::get().reset();

    m_is_get_pointing_mode = false;
    m_wait_for_new_click = false;
    m_magic_cast_time = 0;
    m_point_command_type = -1;

    m_skill_using_status = false;
    m_item_using_status = false;
    m_using_slate = false;

    m_down_skill_index = -1;

    m_ilusion_owner_h = 0;
    m_ilusion_owner_type = 0;

    m_draw_flag = 0;
    m_is_crusade_mode = false;

    m_env_effect_time = GameClock::get_time_ms();

    for (int i = 0; i < game_limits::max_text_dlg_lines; i++)
    {
        m_msg_text_list[i].clear();
        m_msg_text_list2[i].clear();
    }

    m_logout_count = -1;
    m_logout_count_time = 0;
    m_quest.who = 0;
    m_quest.quest_type = 0;
    m_quest.contribution = 0;
    m_quest.target_type = 0;
    m_quest.target_count = 0;
    m_quest.current_count = 0;
    m_quest.x = 0;
    m_quest.y = 0;
    m_quest.range = 0;
    m_quest.is_quest_completed = false;
    m_special_ability_setting_time = 0;
    m_is_f1_help_window_enabled = false;
    for (int i = 0; i < hb::shared::limits::MaxCrusadeStructures; i++)
    {
        m_crusade_structure_info[i].type = 0;
        m_crusade_structure_info[i].side = 0;
        m_crusade_structure_info[i].x = 0;
        m_crusade_structure_info[i].y = 0;
    }
    m_commander_command_requested_time = 0;
    m_top_msg_last_sec = 0;
    m_top_msg_time = 0;

    m_gate_posit_x = m_gate_posit_y = -1;
    m_heldenian_aresden_left_tower = -1;
    m_heldenian_elvine_left_tower = -1;
    m_heldenian_aresden_flags = -1;
    m_heldenian_elvine_flags = -1;
    m_is_xmas = false;
    m_total_party_member = 0;
    m_party_status = 0;
    m_gizon_item_upgrade_left = 0;
}

bool Screen_OnGame::world_ready() const
{
    return m_game->m_init_data_ready && m_game->m_configs_ready;
}

void Screen_OnGame::on_uninitialize()
{
    // Leaving the game (log out, a lost connection) leaves any spectate behind: the next login is the GM's own
    hb::client::spectate::reset();
    text_input_manager::get().end_input();
    audio_manager::get().stop_music();
    // Every way out of the game (Log Out's countdown, a lost connection) ends here: an applied but unconfirmed
    // display change goes back before the system menu is destroyed
    if (m_dialog_box_manager)
    {
        if (auto* sys_menu = m_dialog_box_manager->get_dialog_as<DialogBox_SysMenu>(DialogBoxId::SystemMenu))
            sys_menu->discard_unconfirmed_display();
    }
    m_network_message_manager.reset();
    m_dialog_box_manager.reset();
    m_game->m_player = nullptr;
}

bool Screen_OnGame::on_text_input(uint32_t codepoint)
{
    if (!world_ready()) return false;

    if (!text_input_manager::get().is_active()
        && !config_manager::get().is_toggle_to_chat_enabled()
        && GameModeManager::get_active_overlay() == nullptr
        && codepoint >= 32 && codepoint != 127)
    {
        text_input_manager::get().start_input(
            hb::client::chat_input_x(), CHAT_INPUT_Y(), CGame::ChatMsgMaxLen, m_game->m_chat_msg);
        text_input_manager::get().set_chat_background(true);
        text_input_manager::get().clear_input();
        return true;
    }
    return false;
}

short Screen_OnGame::pick_mouse_x() const
{
    return static_cast<short>(m_world_mouse_x + m_game->m_Camera.pick_offset_x());
}

short Screen_OnGame::pick_mouse_y() const
{
    return static_cast<short>(m_world_mouse_y + m_game->m_Camera.pick_offset_y());
}

bool Screen_OnGame::update_logout_countdown()
{
    if (m_logout_count < 0) m_logout_by_window = false;
    if (m_logout_count > 0) {
        if ((m_time - m_logout_count_time) > 1000) {
            m_logout_count--;
            m_logout_count_time = m_time;
            event_list_manager::get().add_event(hb::client::tr("notice.logout.countdown", {{"seconds", std::format("{}", m_logout_count)}}), 10);
        }
    }
    if (m_logout_count == 0) {
        m_logout_count = -1;
        hb::client::write_settings(m_game);
        m_game->game_link().close();
        audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
        audio_manager::get().stop_sound(sound_type::effect, 38);
        audio_manager::get().stop_music();
        hb::client::change_game_mode(m_game, GameMode::MainMenu);
        return true;
    }
    return false;
}

void Screen_OnGame::show_world()
{
    m_world_shown = true;
    // The fade is drawn over this frame, so the world does not show before it
    GameModeManager::restart_fade_in();
    // The fade suppresses input from the next update on; update_screens lifts this one
    hb::shared::input::set_suppressed(true);
    CursorTarget::set_cursor_status(CursorStatus::AwaitRelease);
    // The location is known only now
    if (audio_manager::get().is_music_enabled())
        hb::client::start_bgm(m_game);
}

void Screen_OnGame::on_update()
{
    std::string G_cTxt;
    short val;

    m_time = GameClock::get_time_ms();

    if (world_ready() && !m_world_shown) show_world();

    m_sMsX = static_cast<short>(hb::shared::input::get_mouse_x());
    m_sMsY = static_cast<short>(hb::shared::input::get_mouse_y());
    const hb::shared::geometry::GamePoint world_mouse = hb::client::world_mouse();
    m_world_mouse_x = static_cast<short>(world_mouse.x);
    m_world_mouse_y = static_cast<short>(world_mouse.y);
    m_sMsZ = static_cast<short>(hb::shared::input::get_mouse_wheel_delta());
    m_cLB = (hb::shared::input::is_mouse_button_pressed(MouseButton::Left) || hb::shared::input::is_mouse_button_down(MouseButton::Left)) ? 1 : 0;
    m_cRB = (hb::shared::input::is_mouse_button_pressed(MouseButton::Right) || hb::shared::input::is_mouse_button_down(MouseButton::Right)) ? 1 : 0;

    m_game->m_cur_time = GameClock::get_time_ms();

    if (!world_ready())
    {
        if (!update_logout_countdown()) hb::client::check_config_wait(m_game);
        return;
    }
    // The spectate bar in place of the HUD panel while watching, the HUD panel back after
    hb::client::spectate::keep_bar(m_game);

    audio_manager::get().set_listener_position(m_game->m_player->m_player_x, m_game->m_player->m_player_y);

    // Pump CControls input for text_input_manager (before Enter key handling)
    text_input_manager::get().update(m_time);

    if (hb::shared::input::is_key_pressed(KeyCode::Enter) == true)
    {
        if ((m_game->get_dialog_box_manager().is_enabled(DialogBoxId::ItemDropExternal) == true) && (m_game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemDropAmount>(DialogBoxId::ItemDropExternal)->m_mode == DialogBox_ItemDropAmount::mode::input) && (m_game->get_dialog_box_manager().get_top_id() == DialogBoxId::ItemDropExternal)) {
            m_game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemDropAmount>(DialogBoxId::ItemDropExternal)->submit(m_skill_using_status);
        }
#ifdef TESTER_ONLY
        else if ((m_game->get_dialog_box_manager().is_enabled(DialogBoxId::ItemCreator) == true) &&
                 (m_game->get_dialog_box_manager().get_top_id() == DialogBoxId::ItemCreator))
        {
            auto* dlg = dynamic_cast<DialogBox_ItemCreator*>(
                m_game->get_dialog_box_manager().get_dialog_box(DialogBoxId::ItemCreator));
            if (dlg) dlg->on_enter_pressed();
        }
#endif // TESTER_ONLY
        else
        {
            if (!text_input_manager::get().is_active()) {
                switch (m_game->m_backup_chat_msg[0]) {
                case '!': case '@': case '#': case '$': case '^':
                    m_game->m_chat_msg.clear();
                    m_game->m_chat_msg += m_game->m_backup_chat_msg[0];
                    text_input_manager::get().start_input(hb::client::chat_input_x(), CHAT_INPUT_Y(), CGame::ChatMsgMaxLen, m_game->m_chat_msg);
                    text_input_manager::get().set_chat_background(true);
                    break;
                default:
                    text_input_manager::get().start_input(hb::client::chat_input_x(), CHAT_INPUT_Y(), CGame::ChatMsgMaxLen, m_game->m_chat_msg);
                    text_input_manager::get().set_chat_background(true);
                    text_input_manager::get().clear_input();
                    break;
                }
            }
            else {
                G_cTxt = text_input_manager::get().get_input_string();
                text_input_manager::get().end_input();
                m_game->m_backup_chat_msg = G_cTxt.c_str();
                if ((m_game->m_cur_time - m_dwPrevChatTime) >= 700) {
                    m_dwPrevChatTime = m_game->m_cur_time;
                    if (!G_cTxt.empty()) {
                        if (!ChatManager::get().is_shout_enabled() && G_cTxt[0] == '!') {
                            event_list_manager::get().add_event(hb::client::tr("chat.public.unavailable"), 10);
                        }
                        else {
                            hb::client::send_chat_message(m_game, G_cTxt.c_str());
                        }
                    }
                }
            }
        }
    }

    m_pivot_x = m_game->m_map_data->m_pivot_x;
    m_pivot_y = m_game->m_map_data->m_pivot_y;
    val = m_game->m_Camera.get_x() - (m_pivot_x * 32);
    m_sDivX = val / 32;
    m_sModX = val % 32;
    val = m_game->m_Camera.get_y() - (m_pivot_y * 32);
    m_sDivY = val / 32;
    m_sModY = val % 32;

    if (update_logout_countdown()) return;

    if (m_game->m_restart_count > 0) {
        if ((m_time - m_game->m_restart_count_time) > 1000) {
            m_game->m_restart_count--;
            m_game->m_restart_count_time = m_time;
            G_cTxt = hb::client::tr("notice.restart.countdown", {{"seconds", std::format("{}", m_game->m_restart_count)}});
            event_list_manager::get().add_event(G_cTxt.c_str(), 10);
        }
    }
    if (m_game->m_restart_count == 0) {
        m_game->m_restart_count = -1;
        {
			hb::net::PacketRequestHeaderOnly req{};
			req.header.msg_id = MsgId::RequestRestart;
			req.header.msg_type = 0;
			m_game->send_game_packet(req);
		}
        return;
    }

    m_game->m_map_data->object_frame_counter(m_game->m_player->m_player_name, m_game->m_Camera.get_x(), m_game->m_Camera.get_y());
    if (m_game->m_effect_manager) m_game->m_effect_manager->update();
    // The action controller ends locks from its own timeline and the shared action table (HH-0133); the
    // animation no longer decides when the player may act.
    m_game->m_player->m_Controller.action().update(GameClock::get_time_ms());
    inventory_manager::get().send_waiting_swaps(); // before the next command: a held attack button leaves them their turn (d-134)
    weather_manager::get().update(m_game->m_cur_time);

    hb::client::command_processor(m_game, m_sMsX, m_sMsY,
        ((m_sDivX + m_pivot_x) * 32 + m_sModX + pick_mouse_x() - 17) / 32 + 1,
        ((m_sDivY + m_pivot_y) * 32 + m_sModY + pick_mouse_y() - 17) / 32 + 1,
        m_cLB, m_cRB);

    m_game->m_Camera.update(m_time);

    // Glare colour offset, a triangle wave 0..25..0 over 4 seconds in the original's 5-bit colour steps
    // (m_iDrawFlag), passed to the additive-offset blend as is.
    {
        constexpr uint32_t glare_peak = 25;
        uint32_t phase = GameClock::get_time_ms() % 4000;
        if (phase < 2000)
            m_draw_flag = (phase * glare_peak) / 2000;
        else
            m_draw_flag = glare_peak - ((phase - 2000) * glare_peak) / 2000;
    }
}

void Screen_OnGame::on_render()
{
    if (!m_world_shown) return;

    m_game->get_dialog_box_manager().update_all();

    // update entity motion interpolation for all tiles, at the time this frame is expected on screen (HH-0140 G3 S2):
    // the frame's one instant from the engine's pacing (HH-0239), which the camera (it follows the player's motion),
    // every entity and the frame trace draw with
    const hb::client::frame_time drawn = m_display_clock.next(m_game->m_Renderer->get_frame_pacing());
    const uint32_t time = drawn.ms;
    for (int y = 0; y < MapDataSizeY; y++) {
        for (int x = 0; x < MapDataSizeX; x++) {
            m_game->m_map_data->m_data[x][y].m_motion.update(time, drawn.fraction);
        }
    }

    // Snap camera to player position BEFORE drawing to eliminate character vibration
    // This ensures viewport and entity position use the same motion offset.
    // The camera takes the player's exact slide position (HH-0239 C3); its whole-pixel origin is floored and the
    // remainder is the camera's sub-pixel part (exactly 0 at rest: whole tiles plus a zero offset).
    int playerDX = m_game->m_player->m_player_x - m_game->m_map_data->m_pivot_x;
    int playerDY = m_game->m_player->m_player_y - m_game->m_map_data->m_pivot_y;
    if (playerDX >= 0 && playerDX < MapDataSizeX && playerDY >= 0 && playerDY < MapDataSizeY)
    {
        // Only apply motion offset when alive — dead players don't move,
        // but NPCs walking over the corpse tile update its motion state
        double camX = (m_game->m_player->m_player_x - VIEW_CENTER_TILE_X()) * 32 - 16;
        double camY = (m_game->m_player->m_player_y - VIEW_CENTER_TILE_Y()) * 32 - 16;
        if (m_game->m_player->m_hp > 0)
        {
            const auto& motion = m_game->m_map_data->m_data[playerDX][playerDY].m_motion;
            camX += motion.m_current_offset_x;
            camY += motion.m_current_offset_y;
        }
        m_game->m_Camera.snap_to(camX, camY);

        int val = m_game->m_Camera.get_x() - (m_pivot_x * 32);
        m_sDivX = val / 32;
        m_sModX = val % 32;
        val = m_game->m_Camera.get_y() - (m_pivot_y * 32);
        m_sDivY = val / 32;
        m_sModY = val % 32;
    }

    // Apply camera shake after position snap so it affects rendering
    if (m_game->m_Camera.apply_shake())
    {
        int val = m_game->m_Camera.get_x() - (m_pivot_x * 32);
        m_sDivX = val / 32;
        m_sModX = val % 32;
        val = m_game->m_Camera.get_y() - (m_pivot_y * 32);
        m_sDivY = val / 32;
        m_sModY = val % 32;
    }

    // Main scene rendering: world pass into the world target on whole pixels at the camera's floored origin;
    // end_world shifts it back by the camera's sub-pixel remainder
    const float camera_subpixel_x = static_cast<float>(m_game->m_Camera.subpixel_x());
    const float camera_subpixel_y = static_cast<float>(m_game->m_Camera.subpixel_y());
    m_game->m_Renderer->begin_world();
    // Names queued outside an entity's draw (corpses) take the composite's shift alone
    m_world_overlay.follow(hb::client::world_overlay_queue::shift_now(m_game->m_Camera, m_game->m_Renderer));

#ifdef DEF_CLAUDE_TESTING
    {
        // The camera as drawn (its whole-pixel origin and the composite's sub-pixel shift) and the player's tile
        // motion it followed (frame_trace, HH-0141)
        const int trace_dx = m_game->m_player->m_player_x - m_game->m_map_data->m_pivot_x;
        const int trace_dy = m_game->m_player->m_player_y - m_game->m_map_data->m_pivot_y;
        EntityMotion motion{};
        if (trace_dx >= 0 && trace_dx < MapDataSizeX && trace_dy >= 0 && trace_dy < MapDataSizeY)
            motion = m_game->m_map_data->m_data[trace_dx][trace_dy].m_motion;
        hb::client::frame_trace::get().note_world(time, m_game->m_Camera.get_x(), m_game->m_Camera.get_y(),
            camera_subpixel_x, camera_subpixel_y, motion.m_is_moving, motion.m_progress, motion.m_current_offset_x, motion.m_current_offset_y);

        // the tracked entity: the loaded cell holding it, whichever path (absolute or nearby offset) placed it
        if (const uint16_t tracked = hb::client::frame_trace::get().tracked_id(); tracked != 0)
        {
            // the first cell holding the id is recorded (an id lives in one cell)
            bool found = false;
            for (int x = 0; x < MapDataSizeX && !found; x++)
            {
                for (int y = 0; y < MapDataSizeY && !found; y++)
                {
                    const CTile& cell = m_game->m_map_data->m_data[x][y];
                    if (cell.m_object_id != tracked)
                        continue;
                    hb::client::frame_trace::get().note_tracked(m_game->m_map_data->m_pivot_x + x, m_game->m_map_data->m_pivot_y + y,
                        cell.m_motion.m_is_moving, cell.m_motion.m_progress, cell.m_motion.m_current_offset_x,
                        cell.m_motion.m_current_offset_y, cell.m_animation.m_action, cell.m_animation.m_current_frame);
                    found = true;
                }
            }
        }
    }
#endif

    FrameTiming::begin_profile(ProfileStage::draw_background);
#ifdef DEF_CLAUDE_TESTING
    const auto background_start = std::chrono::steady_clock::now();
    const uint64_t background_draws_before = m_game->m_Renderer->get_draw_stats().draws;
#endif
    draw_background(m_sDivX, m_sModX, m_sDivY, m_sModY);
#ifdef DEF_CLAUDE_TESTING
    hb::client::frame_trace::get().note_background(
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - background_start).count(),
        m_game->m_Renderer->get_draw_stats().draws - background_draws_before);
#endif
    FrameTiming::end_profile(ProfileStage::draw_background);

    FrameTiming::begin_profile(ProfileStage::draw_effect_lights);
    m_game->m_effect_manager->draw_effect_lights();
    FrameTiming::end_profile(ProfileStage::draw_effect_lights);

    // Tile grid BEFORE objects (so entities draw on top)
    draw_tile_grid();

    FrameTiming::begin_profile(ProfileStage::draw_objects);
#ifdef DEF_CLAUDE_TESTING
    const auto draw_objects_start = std::chrono::steady_clock::now();
#endif
    draw_objects(m_pivot_x, m_pivot_y, m_sDivX, m_sDivY, m_sModX, m_sModY, pick_mouse_x(), pick_mouse_y());
#ifdef DEF_CLAUDE_TESTING
    hb::client::frame_trace::get().note_draw_objects(
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - draw_objects_start).count());
#endif
    FrameTiming::end_profile(ProfileStage::draw_objects);

    FrameTiming::begin_profile(ProfileStage::draw_effects);
    m_game->m_effect_manager->draw_effects();
    FrameTiming::end_profile(ProfileStage::draw_effects);

#ifdef _DEBUG
    draw_spell_target_overlay();
#endif

    // Patching grid overlay (after effects, on top of everything for debug)
    draw_patching_grid();

    FrameTiming::begin_profile(ProfileStage::DrawWeather);
    weather_manager::get().draw();
    FrameTiming::end_profile(ProfileStage::DrawWeather);

    // Chat bubbles and damage numbers join the names already queued by draw_objects
    m_floating_text.queue_visible(-100, 0, LOGICAL_WIDTH(), LOGICAL_HEIGHT(), m_world_overlay);

    if (m_game->m_map_index == 26) {
        m_game->m_effect_sprites[hb::client::effect_sprite::infernia_flame]->draw(1296 - m_game->m_Camera.get_x(), 1283 - m_game->m_Camera.get_y(), m_game->m_entity_state.m_effect_frame % 12, hb::shared::sprite::DrawParams::additive());
        m_game->m_effect_sprites[hb::client::effect_sprite::infernia_flame]->draw(1520 - m_game->m_Camera.get_x(), 1123 - m_game->m_Camera.get_y(), m_game->m_entity_state.m_effect_frame % 12, hb::shared::sprite::DrawParams::additive());
        m_game->m_effect_sprites[hb::client::effect_sprite::infernia_flame]->draw(1488 - m_game->m_Camera.get_x(), 3971 - m_game->m_Camera.get_y(), m_game->m_entity_state.m_effect_frame % 12, hb::shared::sprite::DrawParams::additive());
        m_game->m_effect_sprites[hb::client::effect_sprite::infernia_smoking_flame]->draw(2574 - m_game->m_Camera.get_x(), 3677 - m_game->m_Camera.get_y(), m_game->m_entity_state.m_effect_frame % 12, hb::shared::sprite::DrawParams::additive());
        m_game->m_effect_sprites[hb::client::effect_sprite::infernia_smoking_flame]->draw(3018 - m_game->m_Camera.get_x(), 3973 - m_game->m_Camera.get_y(), m_game->m_entity_state.m_effect_frame % 12, hb::shared::sprite::DrawParams::additive());
    }
    else if (m_game->m_map_index == 27) {
        m_game->m_effect_sprites[hb::client::effect_sprite::infernia_flame]->draw(1293 - m_game->m_Camera.get_x(), 3657 - m_game->m_Camera.get_y(), m_game->m_entity_state.m_effect_frame % 12, hb::shared::sprite::DrawParams::additive());
        m_game->m_effect_sprites[hb::client::effect_sprite::infernia_flame]->draw(944 - m_game->m_Camera.get_x(), 3881 - m_game->m_Camera.get_y(), m_game->m_entity_state.m_effect_frame % 12, hb::shared::sprite::DrawParams::additive());
        m_game->m_effect_sprites[hb::client::effect_sprite::infernia_flame]->draw(1325 - m_game->m_Camera.get_x(), 4137 - m_game->m_Camera.get_y(), m_game->m_entity_state.m_effect_frame % 12, hb::shared::sprite::DrawParams::additive());
        m_game->m_effect_sprites[hb::client::effect_sprite::infernia_flame]->draw(1648 - m_game->m_Camera.get_x(), 3913 - m_game->m_Camera.get_y(), m_game->m_entity_state.m_effect_frame % 12, hb::shared::sprite::DrawParams::additive());
    }

    if ((m_gate_posit_x >= m_game->m_Camera.get_x() / 32) && (m_gate_posit_x <= m_game->m_Camera.get_x() / 32 + VIEW_TILE_WIDTH())
        && (m_gate_posit_y >= m_game->m_Camera.get_y() / 32) && (m_gate_posit_y <= m_game->m_Camera.get_y() / 32 + VIEW_TILE_HEIGHT())) {
        m_game->m_effect_sprites[hb::client::effect_sprite::apocalypse_gate]->draw(m_gate_posit_x * 32 - m_game->m_Camera.get_x() - 96, m_gate_posit_y * 32 - m_game->m_Camera.get_y() - 69, m_game->m_entity_state.m_effect_frame % 30, hb::shared::sprite::DrawParams::additive());
    }

    // Composite the world onto the window, shifted back by the camera's sub-pixel remainder; UI from here on draws
    // in screen space
    m_game->m_Renderer->end_world(camera_subpixel_x, camera_subpixel_y);

    // world_overlay layer: names, chat bubbles, damage numbers, above every world draw
    FrameTiming::begin_profile(ProfileStage::DrawChat);
    m_world_overlay.flush(m_floating_text, m_game->m_cur_time, m_game->m_Renderer);
    FrameTiming::end_profile(ProfileStage::DrawChat);

    // Ground item name (shift-hover): screen space but below dialogs, since its hit test is tile-only
    if (!m_ground_item_tooltip.empty())
        m_ground_item_tooltip.draw(m_sMsX, m_sMsY + 25, m_game->m_Renderer);

    FrameTiming::begin_profile(ProfileStage::DrawDialogs);
    m_game->get_dialog_box_manager().draw_all();
    FrameTiming::end_profile(ProfileStage::DrawDialogs);

    FrameTiming::begin_profile(ProfileStage::DrawMisc);
    if (text_input_manager::get().is_active()) {
        if (text_input_manager::get().shows_chat_background())
            m_game->m_Renderer->draw_rect_filled_to_edges(0, LOGICAL_HEIGHT() - 69, LOGICAL_MAX_X(), 18, hb::shared::render::Color::Black(128));
        text_input_manager::get().show_input();
    }

    event_list_manager::get().show_events(m_game->m_cur_time);

    short tooltip_item_id = CursorTarget::get_selected_id();
    if ((CursorTarget::GetSelectedType() == SelectedObjectType::Item) &&
        (tooltip_item_id >= 0) && (tooltip_item_id < hb::shared::limits::MaxItems) &&
        (m_game->m_player->m_item_list[tooltip_item_id] != 0))
    {
        render_item_tooltip();
    }

    // Druncncity bubbles (throttled to ~30/sec regardless of FPS)
    if (m_game->m_map_index == 25 && (m_game->m_cur_time - m_dwLastBubbleTime) >= 33)
    {
        m_dwLastBubbleTime = m_game->m_cur_time;
        m_game->m_effect_manager->add_effect(EffectType::BUBBLES_DRUNK, m_game->m_Camera.get_x() + rand() % LOGICAL_MAX_X(), m_game->m_Camera.get_y() + rand() % LOGICAL_MAX_Y(), 0, 0, -1 * (rand() % 80), 1);
    }

    if ((m_heldenian_aresden_left_tower != -1) && (m_game->m_cur_location.starts_with("BtField"))) {
        std::string G_cTxt;
        const int text_x = hb::client::ui_edges().left + 10;
        G_cTxt = hb::client::tr("ui.heldenian.hud.aresden_flags",
            {{"count", std::to_string(m_heldenian_aresden_flags)}});
        hb::shared::text::draw_text(GameFont::Default, text_x, 140, G_cTxt.c_str(), hb::shared::text::TextStyle::from_color(GameColors::UIWhite));
        G_cTxt = hb::client::tr("ui.heldenian.hud.elvine_flags",
            {{"count", std::to_string(m_heldenian_elvine_flags)}});
        hb::shared::text::draw_text(GameFont::Default, text_x, 160, G_cTxt.c_str(), hb::shared::text::TextStyle::from_color(GameColors::UIWhite));
        G_cTxt = hb::client::tr("ui.heldenian.hud.aresden_buildings",
            {{"count", std::to_string(m_heldenian_aresden_left_tower)}});
        hb::shared::text::draw_text(GameFont::Default, text_x, 180, G_cTxt.c_str(), hb::shared::text::TextStyle::from_color(GameColors::UIWhite));
        G_cTxt = hb::client::tr("ui.heldenian.hud.elvine_buildings",
            {{"count", std::to_string(m_heldenian_elvine_left_tower)}});
        hb::shared::text::draw_text(GameFont::Default, text_x, 200, G_cTxt.c_str(), hb::shared::text::TextStyle::from_color(GameColors::UIWhite));
    }

    draw_top_msg();

    FrameTiming::end_profile(ProfileStage::DrawMisc);

}

/// <summary>Returns the localized slot label for the item tooltip.</summary>
static std::string tooltip_equip_pos_name(EquipPos pos)
{
	switch (pos)
	{
	case EquipPos::Head:
		return hb::client::tr("ui.item.tooltip.slot.head");
	case EquipPos::Body:
		return hb::client::tr("ui.item.tooltip.slot.body");
	case EquipPos::Arms:
		return hb::client::tr("ui.item.tooltip.slot.arms");
	case EquipPos::Leggings:
		return hb::client::tr("ui.item.tooltip.slot.leggings");
	case EquipPos::Boots:
		return hb::client::tr("ui.item.tooltip.slot.boots");
	case EquipPos::Neck:
		return hb::client::tr("ui.item.tooltip.slot.neck");
	case EquipPos::LeftHand:
		return hb::client::tr("ui.item.tooltip.slot.left_hand");
	case EquipPos::RightHand:
		return hb::client::tr("ui.item.tooltip.slot.right_hand");
	case EquipPos::TwoHand:
		return hb::client::tr("ui.item.tooltip.slot.two_hand");
	case EquipPos::RightFinger:
	case EquipPos::LeftFinger:
		return hb::client::tr("ui.item.tooltip.slot.ring");
	case EquipPos::Back:
		return hb::client::tr("ui.item.tooltip.slot.back");
	case EquipPos::FullBody:
		return hb::client::tr("ui.item.tooltip.slot.full_body");
	default:
		return {};
	}
}

void Screen_OnGame::render_item_tooltip()
{
	std::string G_cTxt;
	short target_id = CursorTarget::get_selected_id();
    CItem* item = m_game->m_player->m_item_list[target_id].get();
    if (!item) return;
    CItem* cfg = hb::client::get_item_config(m_game, item->m_id_num);
    if (!cfg)
    {
        item_tooltip unknown_item;
        unknown_item.add_line(item_name_formatter::get().format(item->m_id_num).name, GameColors::UIWhite);
        unknown_item.draw(m_sMsX, m_sMsY + 25, m_game->m_Renderer);
        return;
    }

    const uint8_t item_color = item->m_instance.item_color;
    auto tooltip_draw = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
    hb::shared::sprite::ISprite* sprite = tooltip_draw.sprite;
    int16_t frame = tooltip_draw.frame;
    bool is_equippable = cfg->is_armor() || cfg->is_weapon() || cfg->is_accessory();

    sprite->draw(m_sMsX - CursorTarget::get_drag_dist_x(), m_sMsY - CursorTarget::get_drag_dist_y(), frame, m_game->m_color_palette.tint(item_color));

    auto itemInfo = item_name_formatter::get().format(item);

    item_tooltip tooltip;

    // 1. Name — dye-colored for prefixed items, special color, or white
    bool has_prefix = item->m_instance.prefix_type != static_cast<uint8_t>(hb::shared::item::AttributePrefixType::None);
    const auto dye = m_game->m_color_palette.find(item_color);
    if (has_prefix && dye)
    {
        tooltip.add_line(itemInfo.name, {dye->r, dye->g, dye->b, 255});
    }
    else if (itemInfo.is_special)
        tooltip.add_line(itemInfo.name, GameColors::UIItemName_Special);
    else
        tooltip.add_line(itemInfo.name, GameColors::UIWhite);

    if (cfg->m_armor_class == armor_class::clothing)
    {
        std::string slot = tooltip_equip_pos_name(cfg->get_equip_pos());
        if (cfg->get_equip_pos() == EquipPos::Leggings)
            slot = cfg->m_is_skirt ? hb::client::tr("ui.item.tooltip.slot.skirt") : hb::client::tr("ui.item.tooltip.slot.pants");
        else if (cfg->get_equip_pos() == EquipPos::Body)
            slot = (cfg->m_gender_requirement == 2) ? hb::client::tr("ui.item.tooltip.slot.bodice") : hb::client::tr("ui.item.tooltip.slot.shirt");
        G_cTxt = hb::client::tr("ui.item.tooltip.category.clothing", {{"slot", slot}});
        tooltip.add_line(G_cTxt, GameColors::InfoGrayLight);
    }
    else if (cfg->m_armor_class == armor_class::armor)
    {
        std::string slot = tooltip_equip_pos_name(cfg->get_equip_pos());
        if (cfg->get_equip_pos() == EquipPos::Body)
            slot = hb::client::tr("ui.item.tooltip.slot.chest");
        G_cTxt = hb::client::tr("ui.item.tooltip.category.armor", {{"slot", slot}});
        tooltip.add_line(G_cTxt, GameColors::InfoGrayLight);
    }
    else if (cfg->is_weapon())
    {
        std::string slot = tooltip_equip_pos_name(cfg->get_equip_pos());
        G_cTxt = hb::client::tr("ui.item.tooltip.category.weapon", {{"slot", slot}});
        tooltip.add_line(G_cTxt, GameColors::InfoGrayLight);
    }
    else if (cfg->get_item_sub_type() == item_sub_type::angelic)
    {
        tooltip.add_line(hb::client::tr("ui.item.tooltip.category.angelic_pendant"), GameColors::InfoGrayLight);
    }
    else if (cfg->get_item_sub_type() == item_sub_type::pendant)
    {
        tooltip.add_line(hb::client::tr("ui.item.tooltip.category.pendant"), GameColors::InfoGrayLight);
    }
    else if (hb::shared::item::magic_gem::is_gem(cfg->m_id_num))
    {
        tooltip.add_line(hb::client::tr("ui.item.tooltip.category.gem"), GameColors::InfoGrayLight);
    }
    else if (cfg->is_accessory())
    {
        std::string slot = tooltip_equip_pos_name(cfg->get_equip_pos());
        G_cTxt = hb::client::tr("ui.item.tooltip.category.accessory", {{"slot", slot}});
        tooltip.add_line(G_cTxt, GameColors::InfoGrayLight);
    }

    const hb::shared::item::item_numbers numbers = cfg->numbers(item->m_instance.made_plus());

    // 3. Base combat stats with inline modifiers
    std::string damage_mod_str;
    std::string defense_mod_str;
    std::string weight_mod_str;
    std::string durability_mod_str;
    for (const auto& eff : itemInfo.effects)
    {
        if (eff.category == effect_category::inline_damage)
        {
            if (!damage_mod_str.empty()) damage_mod_str += hb::client::tr("ui.item.tooltip.inline_effect_separator");
            damage_mod_str += eff.label;
        }
        else if (eff.category == effect_category::inline_defense)
        {
            if (!defense_mod_str.empty()) defense_mod_str += hb::client::tr("ui.item.tooltip.inline_effect_separator");
            defense_mod_str += eff.label;
        }
        else if (eff.category == effect_category::inline_weight)
        {
            if (!weight_mod_str.empty()) weight_mod_str += hb::client::tr("ui.item.tooltip.inline_effect_separator");
            weight_mod_str += eff.label;
        }
        else if (eff.category == effect_category::inline_durability)
        {
            durability_mod_str = eff.value;
        }
    }
    if (!damage_mod_str.empty())
        damage_mod_str = hb::client::tr("ui.item.tooltip.inline_effect", {{"effect", damage_mod_str}});
    if (!defense_mod_str.empty())
        defense_mod_str = hb::client::tr("ui.item.tooltip.inline_effect", {{"effect", defense_mod_str}});
    if (!weight_mod_str.empty())
        weight_mod_str = hb::client::tr("ui.item.tooltip.inline_effect", {{"effect", weight_mod_str}});

    if (cfg->get_equip_pos() == EquipPos::RightHand || cfg->get_equip_pos() == EquipPos::TwoHand)
    {
        auto range = parse_dice(cfg->m_item_effect_value1, cfg->m_item_effect_value2, cfg->m_item_effect_value3 + numbers.damage);
        G_cTxt = hb::client::tr("ui.item.tooltip.damage",
            {{"min", std::to_string(range.min)}, {"max", std::to_string(range.max)}});
        if (!damage_mod_str.empty())
            tooltip.add_dual_line(G_cTxt, GameColors::InfoGrayLight, damage_mod_str, GameColors::UIItemName_Special);
        else
            tooltip.add_line(G_cTxt, GameColors::InfoGrayLight);
    }
    else if (cfg->is_armor() || cfg->get_equip_pos() == EquipPos::LeftHand)
    {
        G_cTxt = hb::client::tr("ui.item.tooltip.defence",
            {{"amount", std::to_string(cfg->m_item_effect_value1)}});
        if (!defense_mod_str.empty())
            tooltip.add_dual_line(G_cTxt, GameColors::InfoGrayLight, defense_mod_str, GameColors::UIItemName_Special);
        else
            tooltip.add_line(G_cTxt, GameColors::InfoGrayLight);
    }

    for (const auto& eff : itemInfo.effects)
    {
        if (eff.category != effect_category::standalone) continue;
        if (eff.label.empty() && eff.value.empty()) continue;
        if (eff.value.empty())
            tooltip.add_line(eff.label, GameColors::InfoGrayLight);
        else
            tooltip.add_dual_line(eff.label, GameColors::InfoGrayLight, eff.value, GameColors::UIItemName_Special);
    }

    auto effectType = cfg->get_item_effect_type();
    if (effectType == ItemEffectType::HP)
    {
        auto range = parse_dice(cfg->m_item_effect_value1, cfg->m_item_effect_value2, cfg->m_item_effect_value3);
        G_cTxt = hb::client::tr("ui.item.tooltip.restores_hp",
            {{"minimum", std::format("{}", range.min)},
             {"maximum", std::format("{}", range.max)}});
        tooltip.add_line(G_cTxt, GameColors::InfoGrayLight);
    }
    else if (effectType == ItemEffectType::MP)
    {
        auto range = parse_dice(cfg->m_item_effect_value1, cfg->m_item_effect_value2, cfg->m_item_effect_value3);
        G_cTxt = hb::client::tr("ui.item.tooltip.restores_mp",
            {{"minimum", std::format("{}", range.min)},
             {"maximum", std::format("{}", range.max)}});
        tooltip.add_line(G_cTxt, GameColors::InfoGrayLight);
    }
    else if (effectType == ItemEffectType::SP)
    {
        auto range = parse_dice(cfg->m_item_effect_value1, cfg->m_item_effect_value2, cfg->m_item_effect_value3);
        G_cTxt = hb::client::tr("ui.item.tooltip.restores_sp",
            {{"minimum", std::format("{}", range.min)},
             {"maximum", std::format("{}", range.max)}});
        tooltip.add_line(G_cTxt, GameColors::InfoGrayLight);
    }
    else if (effectType == ItemEffectType::HPStock)
    {
        auto range = parse_dice(cfg->m_item_effect_value1, cfg->m_item_effect_value2, cfg->m_item_effect_value3);
        G_cTxt = hb::client::tr("ui.item.tooltip.restores_hunger",
            {{"minimum", std::format("{}", range.min)},
             {"maximum", std::format("{}", range.max)}});
        tooltip.add_line(G_cTxt, GameColors::InfoGrayLight);
    }

    if (numbers.level != 0)
    {
        G_cTxt = hb::client::tr("ui.item.requirements.level", {{"level", std::to_string(numbers.level)}});
        tooltip.add_line(G_cTxt, GameColors::InfoGrayLight);
    }

    int light_pct = item->get_light_percent();
    int eff_weight = (light_pct > 0) ? numbers.weight * (100 - light_pct) / 100 : numbers.weight;
    if (is_equippable && eff_weight >= hb::shared::balance::equip_str_threshold)
    {
        int req_str = CItem::required_strength(eff_weight);
        if (cfg->get_equip_pos() == EquipPos::RightHand || cfg->get_equip_pos() == EquipPos::TwoHand)
        {
            int full_speed_str = cfg->m_swing_speed * hb::shared::balance::swing_str_divisor;
            G_cTxt = hb::client::tr("ui.item.tooltip.strength_full_speed",
            {{"strength", std::to_string(req_str)}, {"full_speed", std::to_string(full_speed_str)}});
        }
        else
        {
            G_cTxt = hb::client::tr("ui.item.tooltip.strength",
            {{"strength", std::to_string(req_str)}});
        }
        tooltip.add_line(G_cTxt, GameColors::InfoGrayLight);
    }

    // 7. Weight — using shared weight functions, inline light modifier
    if (numbers.weight > 0)
    {
        float unit_stones = CItem::weight_to_stones(eff_weight);
        if (cfg->is_stackable() && item->m_instance.count > 1)
        {
            int stack_raw = CItem::calc_item_stack_weight(eff_weight, static_cast<int>(item->m_instance.count));
            float total_stones = CItem::weight_to_stones(stack_raw);
            G_cTxt = hb::client::tr("ui.item.tooltip.stack_weight",
                {{"total_stones", std::format("{:.2f}", total_stones)},
                 {"unit_stones", std::format("{:.2f}", unit_stones)}});
        }
        else
        {
            G_cTxt = hb::client::tr("ui.item.tooltip.unit_weight", {{"unit_stones", std::format("{:.2f}", unit_stones)}});
        }
        if (!weight_mod_str.empty())
            tooltip.add_dual_line(G_cTxt, GameColors::InfoGrayLight, weight_mod_str, GameColors::UIItemName_Special);
        else
            tooltip.add_line(G_cTxt, GameColors::InfoGrayLight);
    }

    const int max_durability = hb::client::max_durability(*cfg, item->m_instance, m_game->m_prefix_multiplier);
    if (is_equippable)
    {
        G_cTxt = hb::client::tr("ui.item.tooltip.durability",
            {{"current_durability", std::to_string(item->m_instance.cur_durability)},
             {"max_durability", std::to_string(max_durability)}});
        if (!durability_mod_str.empty())
        {
            // Strong prefix: show boosted durability with green values
            std::string boost_str = hb::client::tr("ui.item.tooltip.inline_effect", {{"effect", durability_mod_str}});
            tooltip.add_dual_line(G_cTxt, GameColors::UIItemName_Special, boost_str, GameColors::UIItemName_Special);
        }
        else
        {
            tooltip.add_line(G_cTxt, GameColors::InfoGrayLight);
        }
    }
    else if (effectType == ItemEffectType::AlterItemDrop && max_durability > 0)
    {
        G_cTxt = hb::client::tr("ui.item.tooltip.usages",
            {{"remaining_uses", std::format("{}", item->m_instance.cur_durability)},
             {"max_uses", std::format("{}", max_durability)}});
        tooltip.add_line(G_cTxt, GameColors::InfoGrayLight);
    }

    if (cfg->is_stackable())
    {
        auto count = std::count_if(m_game->m_player->m_item_list.begin(), m_game->m_player->m_item_list.end(),
            [item](const std::unique_ptr<CItem>& otherItem) {
                return otherItem != nullptr && otherItem->m_id_num == item->m_id_num;
            });

        if (count > 1)
        {
            G_cTxt = hb::client::tr("ui.item.tooltip.total_count", {{"count", std::format("{}", static_cast<int>(count))}});
            tooltip.add_line(G_cTxt, GameColors::UIDescription);
        }
    }

    tooltip.draw(m_sMsX, m_sMsY + 25, m_game->m_Renderer);
}

/// <summary>Debug only: draws faint blue outlines on the tiles the current spell would affect while the player is in targeting mode (m_is_get_pointing_mode).</summary>
/// <tags>spell, targeting, area of effect, debug overlay</tags>
void Screen_OnGame::draw_spell_target_overlay()
{
#ifndef _DEBUG
    return;
#else
    if (!m_is_get_pointing_mode) return;
    if (m_point_command_type < 100) return;

    int magicId = m_point_command_type - 100;
    if (magicId < 0 || magicId >= hb::shared::limits::MaxMagicType) return;
    if (!m_game->m_magic_cfg_list[magicId]) return;

    CMagic* magic = m_game->m_magic_cfg_list[magicId].get();
    if (magic->m_type == 0) return;

    int casterX = m_game->m_player->m_player_x;
    int casterY = m_game->m_player->m_player_y;

    int targetX = ((m_sDivX + m_pivot_x) * 32 + m_sModX + pick_mouse_x() - 17) / 32 + 1;
    int targetY = ((m_sDivY + m_pivot_y) * 32 + m_sModY + pick_mouse_y() - 17) / 32 + 1;

    spell_aoe_params params;
    params.m_magic_type = magic->m_type;
    params.m_aoe_radius_x = magic->m_aoe_radius_x;
    params.m_aoe_radius_y = magic->m_aoe_radius_y;
    params.m_dynamic_pattern = magic->m_dynamic_pattern;
    params.m_dynamic_radius = magic->m_dynamic_radius;

    constexpr int MAX_TILES = 512;
    spell_aoe_tile tiles[MAX_TILES];
    int tileCount = SpellAoE::calculate_tiles(params,
        casterX, casterY, targetX, targetY,
        tiles, MAX_TILES);

    if (tileCount <= 0) return;

    constexpr int HALF_TILE = 16;
    hb::shared::render::Color overlayColor(100, 180, 255, 60);

    for (int i = 0; i < tileCount; i++) {
        int sx = (tiles[i].m_x - (m_sDivX + m_pivot_x)) * 32 - m_sModX - HALF_TILE;
        int sy = (tiles[i].m_y - (m_sDivY + m_pivot_y)) * 32 - m_sModY - HALF_TILE;
        m_game->m_Renderer->draw_rect_outline(sx, sy, 32, 32, overlayColor);
    }
#endif
}

/// <summary>Debug only: draws dark grid lines on the tile boundaries; toggled in F12 > Graphics > Tile Grid.</summary>
/// <tags>tile grid, debug overlay</tags>
/// <remarks>Called before the objects so the grid appears below entities.</remarks>
void Screen_OnGame::draw_tile_grid()
{
#ifndef _DEBUG
    return;
#else
    if (!config_manager::get().is_tile_grid_enabled()) return;
    // Profiled with the map it marks (stages accumulate)
    FrameTiming::begin_profile(ProfileStage::draw_background);

    constexpr int TILE_SIZE = 32;
    constexpr int HALF_TILE = 16;
    constexpr float GRID_ALPHA = 0.18f;

    int screenW = LOGICAL_WIDTH();
    int screenH = LOGICAL_HEIGHT();

    hb::shared::render::Color gridColor(40, 40, 40, static_cast<uint8_t>(GRID_ALPHA * 255));
    for (int x = -m_sModX + HALF_TILE; x <= screenW; x += TILE_SIZE) {
        m_game->m_Renderer->draw_line(x, 0, x, screenH, gridColor);
    }
    for (int y = -m_sModY + HALF_TILE; y <= screenH; y += TILE_SIZE) {
        m_game->m_Renderer->draw_line(0, y, screenW, y, gridColor);
    }
    FrameTiming::end_profile(ProfileStage::draw_background);
#endif
}

/// <summary>Debug only: draws a grid coloured by direction zone; toggled in F12 > Graphics > Patching Grid.</summary>
/// <tags>patching grid, direction, debug overlay</tags>
void Screen_OnGame::draw_patching_grid()
{
#ifndef _DEBUG
    return;
#else
    if (!config_manager::get().is_patching_grid_enabled()) return;
    // Profiled with the map like the tile grid
    FrameTiming::begin_profile(ProfileStage::draw_background);

    constexpr int TILE_SIZE = 32;
    constexpr int HALF_TILE = 16;
    constexpr float ZONE_ALPHA = 0.25f;
    constexpr float GRID_ALPHA = 0.4f;

    int screenW = LOGICAL_WIDTH();
    int screenH = LOGICAL_HEIGHT();

    short playerX = m_game->m_player->m_player_x;
    short playerY = m_game->m_player->m_player_y;

    // Asymmetric zones algorithm (N/S 3:1, E/W 4:1)
    auto calcDir = [](short playerX, short playerY, short destX, short destY) -> int {
        short dx = destX - playerX;
        short dy = destY - playerY;
        if (dx == 0 && dy == 0) return 0;

        short absX = (dx < 0) ? -dx : dx;
        short absY = (dy < 0) ? -dy : dy;

        if (absY == 0) return (dx > 0) ? 3 : 7;  // E or W
        if (absX == 0) return (dy < 0) ? 1 : 5;  // N or S
        if (absY >= absX * 3) return (dy < 0) ? 1 : 5;  // N or S zone
        if (absX >= absY * 4) return (dx > 0) ? 3 : 7;  // E or W zone

        if (dx > 0 && dy < 0) return 2;  // NE
        if (dx > 0 && dy > 0) return 4;  // SE
        if (dx < 0 && dy > 0) return 6;  // SW
        return 8;  // NW
    };

    auto getDirColor = [](int dir, int& r, int& g, int& b) {
        switch (dir) {
            case 1: case 3: case 5: case 7: r = 0; g = 200; b = 0; break;
            case 2: case 4: case 6: case 8: r = 200; g = 0; b = 0; break;
            default: r = 150; g = 0; b = 200; break;
        }
    };

    int startTileX = m_sDivX + m_pivot_x;
    int startTileY = m_sDivY + m_pivot_y;
    int tilesX = (screenW / TILE_SIZE) + 3;
    int tilesY = (screenH / TILE_SIZE) + 3;

    for (int ty = -1; ty < tilesY; ty++) {
        for (int tx = -1; tx < tilesX; tx++) {
            short mapX = static_cast<short>(startTileX + tx);
            short mapY = static_cast<short>(startTileY + ty);

            int dir = calcDir(playerX, playerY, mapX, mapY);
            int r, g, b;
            getDirColor(dir, r, g, b);

            int screenX = tx * TILE_SIZE - m_sModX - HALF_TILE;
            int screenY = ty * TILE_SIZE - m_sModY - HALF_TILE;

            hb::shared::render::Color zoneColor(static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(b), static_cast<uint8_t>(ZONE_ALPHA * 255));
            m_game->m_Renderer->draw_rect_filled(screenX, screenY, TILE_SIZE, TILE_SIZE, zoneColor);
        }
    }

    hb::shared::render::Color overlayGridColor(20, 20, 20, static_cast<uint8_t>(0.35f * 255));
    for (int x = -m_sModX + HALF_TILE; x <= screenW; x += TILE_SIZE) {
        m_game->m_Renderer->draw_line(x, 0, x, screenH, overlayGridColor);
    }
    for (int y = -m_sModY + HALF_TILE; y <= screenH; y += TILE_SIZE) {
        m_game->m_Renderer->draw_line(0, y, screenW, y, overlayGridColor);
    }
    FrameTiming::end_profile(ProfileStage::draw_background);
#endif
}

void Screen_OnGame::item_drop_external_screen(char item_id, short mouse_x, short mouse_y)
{
    std::string name;
    short owner_type = 0, dialog_x, dialog_y;
    short npc_config_id = -1;
    hb::shared::entity::PlayerStatus status;

    if (inventory_manager::get().check_item_operation_enabled(item_id) == false) return;

    if ((m_game->m_mcx != 0) && (m_game->m_mcy != 0) && (abs(m_game->m_player->m_player_x - m_game->m_mcx) <= 8) && (abs(m_game->m_player->m_player_y - m_game->m_mcy) <= 8))
    {
        name.clear();
        m_game->m_map_data->get_owner(m_game->m_mcx, m_game->m_mcy, name, &owner_type, &status, &m_game->m_comm_object_id, &npc_config_id);
        if (m_game->m_player->m_player_name == name)
        {
        }
        else
        {
            const CItem* cfg = hb::client::get_item_config(m_game, m_game->m_player->m_item_list[item_id]->m_id_num);
            if ((!cfg || cfg->is_stackable())
                && (m_game->m_player->m_item_list[item_id]->m_instance.count > 1))
            {
                {
                    auto* drop_box = m_game->get_dialog_box_manager().get_dialog_box(DialogBoxId::ItemDropExternal);
                    drop_box->m_x = mouse_x - 140;
                    drop_box->m_y = static_cast<short>(std::max(mouse_y - 70, hb::client::ui_edges().top));
                }
                auto* dropDlg = m_game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemDropAmount>(DialogBoxId::ItemDropExternal);
                if (hb::shared::owner::can_receive_items(owner_type) && dropDlg)
                {
                    dropDlg->m_drop_x = m_game->m_mcx;
                    dropDlg->m_drop_y = m_game->m_mcy;
                    dropDlg->m_drop_target_type = owner_type;
                    dropDlg->m_drop_target_id = m_game->m_comm_object_id;
                    if (owner_type < 10)
                        dropDlg->m_target_name = name;
                    else
                        dropDlg->m_target_name = npc_config_id;
                }
                else if (dropDlg)
                {
                    dropDlg->m_drop_x = 0;
                    dropDlg->m_drop_y = 0;
                    dropDlg->m_drop_target_type = 0;
                    dropDlg->m_drop_target_id = 0;
                    dropDlg->m_target_name = std::string{};
                }
                m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::ItemDropExternal, item_id, static_cast<int64_t>(m_game->m_player->m_item_list[item_id]->m_instance.count), 0);
            }
            else
            {
                switch (owner_type) {
                case 1:
                case 2:
                case 3:
                case 4:
                case 5:
                case 6:
                {
                    auto* npcDlg = m_game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery);
                    npcDlg->enable_with_target(1, item_id, owner_type, 1, m_game->m_comm_object_id, m_game->m_mcx, m_game->m_mcy, name);
                    dialog_x = mouse_x - 117;
                    dialog_y = mouse_y - 50;
                    hb::client::ui_edges().place_inside(dialog_x, dialog_y, 235, 100);
                    npcDlg->m_x = dialog_x;
                    npcDlg->m_y = dialog_y;
                }	break;

                case hb::shared::owner::Kennedy:
                {
                    auto pkt = hb::net::make_common_request<hb::net::PacketRequestGiveItem>(CommonType::GiveItemToChar);
                    pkt.item_index = static_cast<uint8_t>(item_id);
                    pkt.amount = 1;
                    pkt.target_object_id = static_cast<uint16_t>(m_game->m_comm_object_id);
                    m_game->send_game_packet(pkt);
                    inventory_manager::get().lock_for_reply(item_id);
                }	break;

                case hb::shared::owner::Howard: // Howard
                {
                    auto* npcDlg = m_game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery);
                    npcDlg->enable_with_target(3, item_id, owner_type, 1, m_game->m_comm_object_id, m_game->m_mcx, m_game->m_mcy, npc_config_id);
                    dialog_x = mouse_x - 117;
                    dialog_y = mouse_y - 50;
                    hb::client::ui_edges().place_inside(dialog_x, dialog_y, 235, 100);
                    npcDlg->m_x = dialog_x;
                    npcDlg->m_y = dialog_y;
                }	break;

                case hb::shared::owner::ShopKeeper: // ShopKeeper-W
                case hb::shared::owner::Tom: // Tom
                {
                    auto* npcDlg = m_game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery);
                    npcDlg->enable_with_target(2, item_id, owner_type, 1, m_game->m_comm_object_id, m_game->m_mcx, m_game->m_mcy, npc_config_id);
                    dialog_x = mouse_x - 117;
                    dialog_y = mouse_y - 50;
                    hb::client::ui_edges().place_inside(dialog_x, dialog_y, 235, 100);
                    npcDlg->m_x = dialog_x;
                    npcDlg->m_y = dialog_y;
                }	break;

                default:
                    {
                        if (hb::client::item_drop_history(m_game, m_game->m_player->m_item_list[item_id]->m_id_num))
                        {
                            m_game->get_dialog_box_manager().get_dialog_box(DialogBoxId::ItemDropConfirm)->m_x = mouse_x - 140;
                            m_game->get_dialog_box_manager().get_dialog_box(DialogBoxId::ItemDropConfirm)->m_y = mouse_y - 70;
                            if (m_game->get_dialog_box_manager().get_dialog_box(DialogBoxId::ItemDropConfirm)->m_y < 0) m_game->get_dialog_box_manager().get_dialog_box(DialogBoxId::ItemDropConfirm)->m_y = 0;
                            m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::ItemDropConfirm, item_id, static_cast<int64_t>(m_game->m_player->m_item_list[item_id]->m_instance.count), 0);
                        }
                        else
                        {
                            {
                            	auto pkt = hb::net::make_common_request<hb::net::PacketRequestItemAmount>(CommonType::ItemDrop);
                            	pkt.item_index = static_cast<uint8_t>(item_id);
                            	pkt.amount = 1;
                            	m_game->send_game_packet(pkt);
                            	inventory_manager::get().lock_for_reply(item_id);
                            }
                        }
                    }
                    break;
                }
            }
            inventory_manager::get().lock_item(item_id);
        }
    }
    else
    {
        const CItem* cfg2 = hb::client::get_item_config(m_game, m_game->m_player->m_item_list[item_id]->m_id_num);
        if ((!cfg2 || cfg2->is_stackable())
            && (m_game->m_player->m_item_list[item_id]->m_instance.count > 1))
        {
            {
                auto* drop_box = m_game->get_dialog_box_manager().get_dialog_box(DialogBoxId::ItemDropExternal);
                drop_box->m_x = mouse_x - 140;
                drop_box->m_y = static_cast<short>(std::max(mouse_y - 70, hb::client::ui_edges().top));
            }
            if (auto* dropDlg2 = m_game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemDropAmount>(DialogBoxId::ItemDropExternal))
            {
                dropDlg2->m_drop_x = 0;
                dropDlg2->m_drop_y = 0;
                dropDlg2->m_drop_target_type = 0;
                dropDlg2->m_drop_target_id = 0;
                dropDlg2->m_target_name = std::string{};
            }
            m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::ItemDropExternal, item_id, static_cast<int64_t>(m_game->m_player->m_item_list[item_id]->m_instance.count), 0);
        }
        else
        {
            if (hb::client::item_drop_history(m_game, m_game->m_player->m_item_list[item_id]->m_id_num))
            {
                m_game->get_dialog_box_manager().get_dialog_box(DialogBoxId::ItemDropConfirm)->m_x = mouse_x - 140;
                m_game->get_dialog_box_manager().get_dialog_box(DialogBoxId::ItemDropConfirm)->m_y = mouse_y - 70;
                if (m_game->get_dialog_box_manager().get_dialog_box(DialogBoxId::ItemDropConfirm)->m_y < 0) m_game->get_dialog_box_manager().get_dialog_box(DialogBoxId::ItemDropConfirm)->m_y = 0;
                m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::ItemDropConfirm, item_id, static_cast<int64_t>(m_game->m_player->m_item_list[item_id]->m_instance.count), 0);
            }
            else
            {
                auto pkt = hb::net::make_common_request<hb::net::PacketRequestItemAmount>(CommonType::ItemDrop);
                pkt.item_index = static_cast<uint8_t>(item_id);
                pkt.amount = 1;
                m_game->send_game_packet(pkt);
                inventory_manager::get().lock_for_reply(item_id);
            }
        }
        inventory_manager::get().lock_item(item_id);
    }
}

std::string_view Screen_OnGame::logout_refusal() const
{
    if (m_game->m_player->m_paralyze) return hb::client::tr("notice.logout.refused.held");
    if (m_game->m_player->m_is_poisoned) return hb::client::tr("notice.logout.refused.poisoned");
    return {};
}

bool Screen_OnGame::cancel_logout()
{
    if ((m_logout_count <= 0) || m_game->m_force_disconn) return false;
    m_logout_count = -1;
    return true;
}

void Screen_OnGame::on_logout_effect()
{
    if (m_logout_by_window && !effect_refuses_window_close) return;
    if (cancel_logout())
        event_list_manager::get().add_event(logout_refusal(), 10);
}
