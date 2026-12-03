// screen_on_game.h: Main gameplay screen
// Handles in-game rendering and input processing when player is in the world

#pragma once

#include "game_screen.h"
#include "guild_manager.h"
#include "dialog_box_manager.h"
#include "network_message_manager.h"
#include "fishing_manager.h"
#include "crafting_manager.h"
#include "quest_manager.h"
#include "player_renderer.h"
#include "npc_renderer.h"
#include "floating_text_manager.h"
#include "world_overlay_queue.h"
#include "item_tooltip.h"
#include "player_status_data.h"
#include "display_clock.h"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <array>
#include "game_constants.h"
#include "global_def.h"
#include "net_constants.h"

class CGame;
class CPlayer;

namespace hb::client
{
	/// <summary>Shows a message across the top of the screen for a number of seconds, replacing the one there.</summary>
	/// <tags>top message, notice, hud</tags>
	void set_top_msg(CGame* game, std::string_view string, unsigned char last_sec,
		std::optional<std::uint32_t> received_at = std::nullopt);
}

namespace hb::client::action { struct action_handler; }

class Screen_OnGame : public IGameScreen
{
public:
    SCREEN_TYPE(Screen_OnGame)

    GameMode get_game_mode() const override { return GameMode::MainGame; }

    explicit Screen_OnGame(CGame* game);
    ~Screen_OnGame() override = default;

    void on_initialize() override;
    void on_uninitialize() override;
    /// <summary>True once the session's init data and configs are in; until then the screen draws no world and takes no keys. Teleports, Restart and server changes leave it true.</summary>
    /// <tags>world ready, login, init data</tags>
    bool world_ready() const;
    void on_update() override;
    void on_render() override;
    bool on_text_input(uint32_t codepoint) override;
    bool on_key_down(KeyCode key) override;
    bool on_key_up(KeyCode key) override;
    bool on_game_msg(uint32_t msg_id, uint16_t msg_type, char* data, uint32_t msg_size) override;
    /// <summary>Handles a login-server reply in the game: a refused server change shows the login-result overlay, which returns to the main menu.</summary>
    /// <tags>server change, refusal, login result</tags>
    bool on_net_response(uint16_t response_type, char* data, uint32_t msg_size) override;

    void item_drop_external_screen(char item_id, short mouse_x, short mouse_y);
    DialogBoxManager& get_dialog_box_manager() { return *m_dialog_box_manager; }
    fishing_manager& get_fishing_manager() { return m_fishing_manager; }
    crafting_manager& get_crafting_manager() { return m_crafting_manager; }
    quest_manager& get_quest_manager() { return m_quest_manager; }
    CPlayerRenderer& get_player_renderer() { return m_player_renderer; }
    CNpcRenderer& get_npc_renderer() { return m_npc_renderer; }
    floating_text_manager& get_floating_text() { return m_floating_text; }

    // Player lifecycle — static because there's only ever one player
    static void create_player();
    static void destroy_player();
    static CPlayer* get_player() { return s_player.get(); }

    void register_hotkeys();

    void draw_objects(short pivot_x, short pivot_y, short div_x, short div_y, short mod_x, short mod_y, short mouse_x, short mouse_y);
    void draw_background(short div_x, short mod_x, short div_y, short mod_y);
    void draw_top_msg();
    static void draw_character_body(CGame& game, short sX, short sY, short type);
    void draw_object_name(short screen_x, short screen_y, std::string_view name, const hb::shared::entity::PlayerStatus& status, uint16_t object_id);
    void draw_npc_name(short screen_x, short screen_y, short owner_type, const hb::shared::entity::PlayerStatus& status, short npc_config_id = -1);
    void draw_object_foe(int ix, int iy, int frame);
    void draw_angel(int sprite, short sX, short sY, char frame, uint32_t time);
    void dk_glare(int weapon_color, int16_t weapon_item_id, int* weapon_glare);
    /// <summary>The Abaddon corpse's lightning, its shape fixed by seed (the corpse's object id).</summary>
    void abaddon_corpse(int sX, int sY, std::uint32_t seed);
    /// <summary>Draws the entity in m_entity_state performing the row's action, by the player or NPC renderer; an undrawn row (NullAction) draws nothing and returns the empty rect.</summary>
    /// <tags>entity, draw, action row, renderer</tags>
    hb::shared::sprite::BoundRect draw_object_for(const hb::client::action::action_handler& handler, int indexX, int indexY, int sX, int sY, bool trans, uint32_t time);
    hb::shared::sprite::BoundRect draw_object_on_dead(int indexX, int indexY, int sX, int sY, bool trans, uint32_t time);

private:
    /// <summary>Forgets everything the last session left: this screen's fields, CGame's session fields, and each manager's own state. Name and level of the chosen character, account and configs stay.</summary>
    /// <tags>session, login, logout, reset</tags>
    void reset_session();
    /// <summary>Counts the logout down; at 0 it ends the connection and returns true, with the main menu on its way.</summary>
    /// <tags>logout, countdown</tags>
    bool update_logout_countdown();
    /// <summary>Starts the world's fade-in and music at the first ready update, which takes no input; a button already down does nothing in the world until it is released.</summary>
    /// <tags>login, world ready, fade, input, mouse button</tags>
    void show_world();

    void hotkey_use_health_potion();
    void hotkey_use_mana_potion();
    void hotkey_tab_toggle_combat();
    void hotkey_escape();
    void hotkey_special_ability();
    void hotkey_load_backup_chat();
    void hotkey_whisper_cycle_up();
    void hotkey_whisper_cycle_down();
    void hotkey_toggle_force_attack();
    void hotkey_cycle_detail_level();
    void hotkey_toggle_sound_and_music();
    void hotkey_whisper_target();

    void render_item_tooltip();
    /// <summary>Queues one name-plate line: anchor in world-target pixels, line_y in UI units below it.</summary>
    /// <tags>name plate, text, world overlay</tags>
    void queue_name_line(short screen_x, short screen_y, int line_y, std::string text, const hb::shared::text::TextStyle& style);
    void draw_tile_grid();
    void draw_patching_grid();
    void draw_spell_target_overlay();

public:
    bool m_is_get_pointing_mode = false;
    bool m_wait_for_new_click = false;
    uint32_t m_magic_cast_time = 0;
    int m_point_command_type = -1;
    bool m_skill_using_status = false;
    bool m_item_using_status = false;
    // The server drops a potion or scroll use that comes within 100 ms of the last one it accepted (d-076), so the
    // next is sent only 110 ms after the reply that freed the last; the server's gap is then always longer. The 10 ms
    // is a margin over the server's 100 ms, since both clocks count whole milliseconds.
    static constexpr uint32_t item_use_interval_ms = 110;
    uint32_t m_item_use_released_ms = 0;
    void release_item_use();     // clears m_item_using_status and notes when
    bool item_use_ready() const; // whether a potion or scroll use may be sent now
    bool m_using_slate = false;
    int m_down_skill_index = -1;
    int m_ilusion_owner_h = 0;
    char m_ilusion_owner_type = 0;
    int m_draw_flag = 0;
    bool m_is_crusade_mode = false;
    uint32_t m_env_effect_time = 0;
    /// <summary>Text-dialog lines (Text dialog); an empty line is unset, blank lines are stored as " ".</summary>
    /// <tags>text dialog, lines, contents</tags>
    std::array<std::string, game_limits::max_text_dlg_lines> m_msg_text_list;
    /// <summary>NPC-talk dialog lines; an empty line is unset, blank lines are stored as "  ".</summary>
    /// <tags>npc talk, quest, lines, contents</tags>
    std::array<std::string, game_limits::max_text_dlg_lines> m_msg_text_list2;
    int m_logout_count = -1;
    uint32_t m_logout_count_time = 0;
    // The window's X and Alt+F4 also start the countdown, but an effect does not refuse it: a window can always be closed
    static constexpr bool effect_refuses_window_close = false;
    bool m_logout_by_window = false;
    /// <summary>Why the player may not log out now (held, paralysed or poisoned, d-119); empty when he may.</summary>
    /// <tags>logout, status effect</tags>
    std::string_view logout_refusal() const;
    /// <summary>Stops a running voluntary logout countdown and returns whether it stopped.</summary>
    /// <tags>logout, countdown</tags>
    bool cancel_logout();
    /// <summary>An effect that refuses a logout has landed.</summary>
    void on_logout_effect();
    struct {
        bool is_quest_completed = false;
        short who = 0, quest_type = 0, contribution = 0, target_type = 0, target_count = 0, x = 0, y = 0, range = 0;
        short current_count = 0;
        std::string target_name;
    } m_quest;
    uint32_t m_special_ability_setting_time = 0;
    bool m_is_f1_help_window_enabled = false;
    struct {
        short x = 0, y = 0;
        char type = 0;
        char side = 0;
    } m_crusade_structure_info[hb::shared::limits::MaxCrusadeStructures]{};
    uint32_t m_commander_command_requested_time = 0;
    unsigned char m_top_msg_last_sec = 0;
    uint32_t m_top_msg_time = 0;
    std::uint64_t m_top_msg_generation = 0;
    std::string m_top_msg;
    int m_gate_posit_x = -1;
    int m_gate_posit_y = -1;
    int m_heldenian_aresden_left_tower = -1;
    int m_heldenian_elvine_left_tower = -1;
    int m_heldenian_aresden_flags = -1;
    int m_heldenian_elvine_flags = -1;
    bool m_is_xmas = false;
    int m_total_party_member = 0;
    int m_party_status = 0;
    int m_gizon_item_upgrade_left = 0;

private:
    short m_sMsX = 0;   // Mouse in UI units: dialogs, tooltips, dragged item
    short m_sMsY = 0;
    short m_world_mouse_x = 0;  // Mouse in world-target units, as read in on_update
    short m_world_mouse_y = 0;
    // The mouse as picking reads it (tiles and objects): the composite shows the world the camera's sub-pixel
    // remainder left/up of the target (HH-0239 C3), so the point moves on by the camera's current pick offset
    short pick_mouse_x() const;
    short pick_mouse_y() const;
    short m_sMsZ = 0;
    char m_cLB = 0;
    char m_cRB = 0;
    uint32_t m_time = 0;
    short m_sDivX = 0;
    short m_sModX = 0;
    short m_sDivY = 0;
    short m_sModY = 0;
    short m_pivot_x = 0;
    short m_pivot_y = 0;

    // The time each frame draws motion at: the expected display time, not the update's (HH-0140 G3 S2)
    hb::client::display_clock m_display_clock;
    // Entity draws land at their exact motion offset (HH-0141, HH-0239 C3): the renderers place an entity at its
    // truncated offset and this sets the renderer's sub-pixel draw offset to the rest, from the motion of map data
    // cell (data_x, data_y); a cell off the map data (a corpse passes -1) or the end of an entity's draw sets 0.
    // Names queued next follow it.
    void place_entity_draws(int data_x, int data_y);

    bool m_world_shown = false; // show_world() has run

    uint32_t m_dwPrevChatTime = 0;
    uint32_t m_dwLastBubbleTime = 0;
    guild_manager m_guild_manager;
    fishing_manager m_fishing_manager;
    crafting_manager m_crafting_manager;
    quest_manager m_quest_manager;
    std::unique_ptr<DialogBoxManager> m_dialog_box_manager;
    std::unique_ptr<NetworkMessageManager> m_network_message_manager;

    CPlayerRenderer m_player_renderer;
    CNpcRenderer m_npc_renderer;
    floating_text_manager m_floating_text;

    // Screen-space layers filled during the world pass, drawn after end_world()
    hb::client::world_overlay_queue m_world_overlay;  // names, chat bubbles, damage numbers
    item_tooltip m_ground_item_tooltip;               // shift-hover name of an item on the ground

    static std::unique_ptr<CPlayer> s_player;
};
