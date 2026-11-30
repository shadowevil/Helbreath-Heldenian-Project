#pragma once

#include "native_types.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <ctime>
#include <cstring>
#include <memory>
#include <fstream>
#include <iostream>
#include <iosfwd>
#include <vector>
#include <sstream>
#include <array>
#include <string>
#include <string_view>
#include <format>
#include <unordered_map>

#include <functional>
#ifdef DEF_CLAUDE_TESTING
#include <chrono>
#endif

#include "global_def.h"
#include "login_version.h"
#include "game_geometry.h"
#include "renderer.h"
#include "renderer_factory.h"
#include "sprite.h"
#include "sprite_factory.h"
#include "sprite_collection.h"
#include "text_renderer.h"
#include "bitmap_font.h"
#include "bitmap_font_factory.h"
#include "input.h"
#include "asio_socket.h"
#include "net_link.h"
#include "sprite_id.h"
#include "cursor_art.h"
#include "misc.h"
#include "common_types.h"
#include "effect.h"
#include "map_data.h"
#include "action_id.h"
#include "action_id_client.h"
#include "net_messages.h"
#include "server_clock.h"
#include "char_info.h"
#include "item/item.h"
#include "magic.h"
#include "skill.h"
#include "dynamic_object_id.h"
#include "build_item.h"
#include "dialog_box_manager.h"
#include "effect_manager.h"
#include "cursor_target.h"
#include "player.h"
#include "entity_render_state.h"
#include "camera.h"
#include "game_mode_manager.h"
#include "game_timer.h"
#include "game_constants.h"
#include "application.h"
#include "game_events.h"
#include "formula_engine.h"
#include "agent_bridge_config.h"
#include "panel_kit.h"
#include "copyright_notice.h"
#include "hud_kit.h"
#ifdef DEF_CLAUDE_TESTING
namespace hb::client { class agent_bridge; }
#endif

// Overlay types for popup screens that render over base screens
enum class OverlayType {
	None = 0,
	Connecting,
	WaitingResponse,
	LogResMsg,
	QueryDeleteCharacter
};

struct item_draw_ref
{
	hb::shared::sprite::ISprite* sprite;
	int16_t frame;
};

// Temporary storage for character creation screen data
struct char_creation_data
{
	std::string player_name;
	int8_t gender = 0, skin_col = 0, hair_style = 0, hair_col = 0, under_col = 0;
	int8_t stat_str = 10, stat_vit = 10, stat_dex = 10;
	int8_t stat_int = 10, stat_mag = 10, stat_chr = 10;
};

// One entity update, from one EntityUpdates entry (HH-0207). entity_updates_handler only fills it; apply_entity_event
// holds every side effect.
struct entity_event
{
	enum class kind
	{
		motion,      // event_type is a Type::* value (stop, move, attack, damage, ...)
		appear,      // entity enters view
		leave,       // entity leaves view
	};

	kind what = kind::motion;
	uint16_t event_type = 0;
	uint16_t object_id = 0;
	short map_x = -1;
	short map_y = -1;
	short owner_type = 0;
	short npc_config_id = -1;
	int value1 = 0;
	short value2 = 0;
	short value3 = 0;
	uint8_t damage_flags = 0; // hb::shared::action::damage_flag of a damage, damage_move or dying event
	int location = 0;
	direction dir = direction{};
	std::string name;
	hb::shared::entity::PlayerAppearance appearance;
	hb::shared::entity::PlayerStatus status;
};

namespace hb { namespace net { struct packet_base; } }

class floating_text_manager;
class Screen_OnGame;

class CGame : public hb::shared::render::application
{
public:
	CGame(hb::shared::types::NativeInstance native_instance, int icon_resource_id);
	~CGame() override;

	// Active screen shortcut — set/cleared by GameModeManager on screen transitions
	IGameScreen* m_active_screen = nullptr;

	template<typename T>
	T* get_active_screen_as() { return GameModeManager::get_active_screen_as<T>(); }

	// Routes through the active Screen_OnGame
	DialogBoxManager& get_dialog_box_manager();
	Screen_OnGame* on_game();

	void connect_to_game_server();

	// --- application overrides ---
	bool on_initialize() override;
	bool on_start() override;
	void on_uninitialize() override;
	void on_run() override;
	void on_event(const hb::shared::render::event& e) override;
	bool on_native_message(uint32_t message, uintptr_t wparam, intptr_t lparam) override;
	void on_key_event(KeyCode key, bool pressed) override;
	bool on_text_input(hb::shared::types::NativeWindowHandle hwnd,
	                   uint32_t message, uintptr_t wparam, intptr_t lparam) override;
	/// <summary>Draws the buff auras around a player, such as defense shield and protection from magic or arrow.</summary>
	/// <tags>aura, defense shield, magic protection, protection from arrow</tags>
	void check_active_aura(short sX, short sY, uint32_t time, short owner_type);
	/// <summary>Draws the poison aura around a player.</summary>
	/// <tags>aura, poison</tags>
	void check_active_aura2(short sX, short sY, uint32_t time, short owner_type);

	// Camera for viewport management
	CCamera m_Camera;

#ifdef DEF_CLAUDE_TESTING
	// Launch flags for the agent bridge; GameMain fills them after initialize(), before run()
	hb::client::agent_bridge_config m_agent_bridge_config;
	// Started at the end of on_start (inside run()), polled at the top of on_update
	std::unique_ptr<hb::client::agent_bridge> m_agent_bridge;
#endif

	void read_settings();
	void write_settings();

	void create_screen_shot();   // Queues a screenshot of the next rendered frame
	void save_screen_shot();     // Stamps and saves the frame; on_render calls it before the present
	void crusade_war_result(int winner_side);
	void crusade_contribution_result(int war_contribution);
	void cannot_construct(int code);
	void set_top_msg(const char* string, unsigned char last_sec);
	void grand_magic_result(const char* map_name, int ares_crusade_points, int elv_crusade_points, int ares_industry_points, int elv_industry_points, int ares_crusade_casualties, int ares_industry_casualties, int elv_crusade_casualties, int elv_industry_casualties);
	void meteor_strike_coming(int code);

	/// <summary>Draws a text button of the old Button sheet from the panel kit; not a sprite draw.</summary>
	/// <tags>button, panel kit, ui, text button</tags>
	/// <param name="sX">With sY, where the old frame was drawn.</param>
	/// <param name="frame">Picks the label, size, placement offset and hover state (button_frames.h).</param>
	void draw_text_button(int sX, int sY, int frame, bool is_trans = false);
	/// <summary>Draws the same button into r instead of the frame's own place and size; the label keeps the kit's size.</summary>
	/// <tags>button, panel kit, ui, text button</tags>
	void draw_text_button_in(int frame, const hb::client::kit_rect& r, bool is_trans = false);
	void draw_new_dialog_box(char type, int sX, int sY, int frame, bool is_no_color_key = false, bool is_trans = false);
	/// <summary>Loads the panel kit (sprites/panelkit) and the HUD kit (sprites/hudkit).</summary>
	/// <tags>panel kit, hud kit, ui, loading</tags>
	/// <returns>False, logged, when either is missing or bad.</returns>
	/// <remarks>Screen_Loading calls it once and treats false as a fatal load error.</remarks>
	bool load_ui_kits();
	/// <summary>Returns the required kits loaded by load_ui_kits before any screen draws.</summary>
	/// <tags>panel kit, hud kit, ui</tags>
	/// <exception cref="std::logic_error">Thrown when used before load_ui_kits.</exception>
	hb::client::panel_kit& get_panel_kit();
	hb::client::copyright_notice& get_copyright_notice();   // the front-end screens' copyright lines (HH-0088)
	hb::client::hud_kit& get_hud_kit();
	void request_map_status(const char* map_name, int mode);
	std::string format_comma_number(uint64_t value);

	void set_ilusion_effect(int owner_h);
	void noticement_handler(char* data, uint32_t msg_size);
	CItem* get_item_config(int item_id) const;
	item_draw_ref get_item_draw(int16_t display_id, int atlas_type, bool is_female);
	short find_item_id_by_name(const char* item_name);
	void load_game_msg_text_contents();
	const char* get_npc_config_name_by_id(short npcConfigId) const;
	short resolve_npc_type(short npcConfigId) const;

	void use_shortcut( int num );
	void draw_cursor();
	void on_update();   // Logic update: audio, timers, network, game state
	void update_alt_enter();   // Alt+Enter: windowed <-> the saved fullscreen mode, on every screen
	bool m_alt_enter_latched = false;   // the chord is held: its Enter stays hidden from the screens
	void on_render();   // render only: clear backbuffer -> draw -> flip
	void update_holiday_tiles();  // Swap holiday tile variants based on current month

	void npc_talk_handler(char* packet_data, uint32_t msg_size);
	void set_camera_shaking_effect(short dist, int mul = 0);
	void clear_skill_using_status();
	bool check_ex_id(std::string_view name);
	bool check_local_chat_command(const char* pMsg);
	char get_official_map_name(const char* map_name, char* name);
	char get_hardcoded_map_index(const char* map_name, char* name);
	uint32_t get_level_exp(int level);
	void draw_version();
	bool is_item_on_hand();
	void dynamic_object_handler(char* data, uint32_t msg_size);
	bool has_item_with_sub_type(hb::shared::item::item_sub_type::item_sub_type sub_type);
	void load_text_dlg_contents(int type);
	int  load_text_dlg_contents2(int type);
	void retrieve_item_handler(char* data, uint32_t msg_size);
	void civil_right_admission_handler(char* data, uint32_t msg_size);
	void request_teleport_and_wait_data();
	void point_command_handler(int indexX, int indexY, char item_id = -1);
	void add_event_list(const char* txt, char color = 0, bool dup_allow = true);
	void common_event_handler(char* data, uint32_t msg_size);
	void init_item_list(char* packet_data, uint32_t msg_size);
	hb::shared::sprite::BoundRect draw_object_on_move_for_menu(int indexX, int indexY, int sX, int sY, bool trans, uint32_t time, bool draw_shadow = false);
	void chat_msg_handler(char* packet_data, uint32_t msg_size);
	void release_unused_sprites();
	/// <summary>Pins the current map's tile and object sprites against release_unused_sprites and preloads the ones around the player's start.</summary>
	/// <tags>sprite, map, preload, memory</tags>
	/// <remarks>HH-0141. Call after the map file and pivot are set.</remarks>
	void pin_map_tile_sprites();
	void handle_key_up(KeyCode key);
	void change_game_mode(GameMode mode);
	void log_recv_msg_handler(char* data, uint32_t msg_size);
	void log_response_handler(char * packet_data, uint32_t msg_size);
	void on_log_socket_event();  // dispatches the login link's events from the network thread
	void on_timer();
	/// <summary>Handles an EntityUpdates frame: decodes the whole frame, then applies its entries in order; a refused frame applies none.</summary>
	/// <tags>entity updates, network, packet, entity event</tags>
	void entity_updates_handler(const char* data, uint32_t msg_size);
	void apply_entity_event(entity_event& ev);
	// apply_entity_event's reactions by action, after set_owner (the client action rows' on_event, HH-0265 C5)
	void react_to_cast(const entity_event& ev);  // Magic: the spell's name over the caster
	void react_to_dying(const entity_event& ev); // Dying: the killing blow's damage text
	void react_to_hit(const entity_event& ev);   // Damage, DamageMove: damage text; the local player's hit lock
	void react_to_swing(const entity_event& ev); // Attack, AttackMove: the local player's swing logs value3's magic name
#ifdef DEF_CLAUDE_TESTING
	// Debug hooks on the EntityUpdates path (HH-0207 T6, HH-0237), driven by the bridge command entity_test.
	static constexpr std::size_t entity_test_max_held = 8;
	struct entity_test_hooks
	{
		struct held_frame
		{
			std::vector<char> bytes;
			std::chrono::steady_clock::time_point due; // time_point::max() = until a release
		};
		bool forget_armed = false;  // the next body entry for forget_id is applied as a body-less stop (an unknown id)
		uint16_t forget_id = 0;
		bool hold_armed = false;    // the next frame with a body entry (for hold_id when not 0) is held back
		uint16_t hold_id = 0;
		bool hold_until_release = true;
		int hold_ms = 0;
		std::vector<held_frame> held;
		bool replaying = false;     // a held frame is being handled: the hooks do not fire again
	};
	entity_test_hooks m_entity_test;
	void entity_test_pump();        // once per update: handles every held frame whose time has come
	void entity_test_release_all(); // handles every held frame now
#endif
	/// <summary>Returns the spell config at index, or nullptr when the index is out of range or the slot is empty.</summary>
	/// <tags>magic, spell, config</tags>
	/// <param name="index">A wire value.</param>
	const CMagic* magic_config(int index) const;
	void read_map_data(short pivot_x, short pivot_y, const char* packet_data, std::size_t size);
	void init_data_response_handler(char* packet_data, uint32_t msg_size);
	void init_player_response_handler(char* data, uint32_t msg_size);
	void connection_establish_handler(char where);
	void motion_response_handler(char* packet_data, std::size_t msg_size);
	void game_recv_msg_handler(uint32_t msg_size, char * data);
	// Routes through the active Screen_OnGame
	floating_text_manager& get_floating_text();
	// --- Packet transport API (caller constructs packet, CGame owns the wire) ---
	bool send_game_packet_impl(const hb::net::packet_base& pkt, size_t size, bool encrypt = true);

	template<typename PacketT>
	bool send_game_packet(const PacketT& pkt, bool encrypt = true)
	{
		return send_game_packet_impl(pkt, sizeof(PacketT), encrypt);
	}

	bool send_game_packet_raw(const char* data, uint32_t size, bool encrypt = true);
	bool send_chat_message(const char* text);
	// What a CommandMotion request carries past the shared base: the target for Attack and AttackMove, the spell for
	// Magic. Other actions leave it empty.
	struct motion_payload
	{
		int16_t target_x = 0;
		int16_t target_y = 0;
		int16_t attack_type = 0;
		uint16_t target_id = 0;
		int16_t magic_type = 0;
	};
	/// <summary>The one path for a CommandMotion request: records it in the action controller's in-flight ring, which gives it its seq, and sends it from the player's tile.</summary>
	/// <tags>motion, network, command, action controller, seq</tags>
	/// <remarks>HH-0134. Call it before the player's tile is moved for a step.</remarks>
	void send_motion(uint16_t action, direction dir, const motion_payload& payload);
	void send_motion(uint16_t action, direction dir) { send_motion(action, dir, motion_payload{}); }
	/// <summary>Sends a predicted step (Move, Run or DamageMove): faces dir, sends it, moves the player onto the next tile and locks for the step.</summary>
	/// <tags>motion, step, prediction, move, run</tags>
	/// <remarks>The caller has already decided the step may be taken.</remarks>
	void send_step(uint16_t action, direction dir);
	/// <summary>Sends the spell release (PacketRequestCastMagic): the tile aimed at, the spell and the object under the cursor.</summary>
	/// <tags>magic, cast, network, spell</tags>
	/// <param name="magic_type">The spell id, 0-99.</param>
	/// <param name="target_object_id">The object under the cursor; 0 means none.</param>
	void send_cast_magic(int16_t target_x, int16_t target_y, int16_t magic_type, uint16_t target_object_id);

	void set_pending_login_packet_impl(const hb::net::packet_base& pkt, size_t size);

	/// <summary>Queues a request for the login server, sent once the connection is up.</summary>
	/// <tags>login, network, clock skew, build token</tags>
	/// <param name="connect_port">The port the request connects to; 0 means the normal login port.</param>
	/// <remarks>This starts a new request, so it re-arms the one clock-skew retry. A request that carries a build token is remembered so it can be re-signed.</remarks>
	template<typename PacketT>
	void set_pending_login_packet(const PacketT& pkt, int connect_port = 0)
	{
		set_pending_login_packet_impl(pkt, sizeof(PacketT));
		m_clock_skew_retried = false;
		m_login_port = (connect_port != 0) ? connect_port : m_log_server_port;
		if constexpr (requires { pkt.build_proof; })
		{
			m_login_resign = [pkt](std::vector<char>& out, std::int32_t window_offset)
			{
				PacketT signed_copy = pkt;
				hb::client::fill_login_version(signed_copy, window_offset);
				const char* bytes = reinterpret_cast<const char*>(&signed_copy);
				out.assign(bytes, bytes + sizeof(PacketT));
			};
		}
		else
		{
			m_login_resign = nullptr;
		}
	}

	/// <summary>Reconnects and resends the last signed login request with the server's clock window.</summary>
	/// <tags>login, clock skew, retry, build token</tags>
	/// <returns>False when it cannot or must not retry: no signed request, already retried once, or offset out of bounds.</returns>
	bool retry_login_with_server_window(uint32_t server_window);

	bool check_send_result(int result);
	void command_processor(short mouse_x, short mouse_y, short tile_x, short tile_y, char left_button, char right_button);
	bool process_left_click(short mouse_x, short mouse_y, short tile_x, short tile_y, uint32_t current_time, uint16_t& action_type);
	bool process_right_click(short mouse_x, short mouse_y, short tile_x, short tile_y, uint32_t current_time, uint16_t& action_type);
	void process_motion_commands(uint16_t action_type);
	// process_motion_commands' per-command blocks (the client action rows' execute, HH-0265 C6); action_type is the clicked attack type
	void execute_step(uint16_t action_type);     // Move, Run, DamageMove
	void execute_swing(uint16_t action_type);    // Attack
	void execute_dash(uint16_t action_type);     // AttackMove
	void execute_get_item(uint16_t action_type); // GetItem
	void execute_cast(uint16_t action_type);     // Magic
	void on_game_socket_event();  // dispatches the game link's events from the network thread
	void dispatch_link_events(ServerType server);
	void handle_key_down(KeyCode key);
	// Platform specifics (passed from main, used in on_initialize)
	hb::shared::types::NativeInstance m_native_instance;
	int m_icon_resource_id;

	void start_bgm();  // Forwards to audio_manager based on current location

	/// <summary>Returns the hero set the character wears: 0 none, 1 warrior, 2 mage.</summary>
	/// <tags>hero set, hero armor, warrior, mage</tags>
	int has_hero_set(const hb::shared::entity::PlayerAppearance& appr, short OwnerType);

	short totalItemRepair;
	int totalPrice;
	struct
	{
		char index;
		short price;
	} m_repair_all[hb::shared::limits::MaxItems];

	bool item_drop_history(short item_id);

	GameTimer m_game_timer;




	class hb::shared::render::IRenderer* m_Renderer;  // Abstract renderer interface
	std::unique_ptr<hb::shared::sprite::ISpriteFactory> m_sprite_factory;  // Sprite factory for creating sprites
	hb::shared::sprite::SpriteCollection m_sprite;
	hb::shared::sprite::SpriteCollection m_tile_spr;
	std::vector<bool> m_map_tile_sprite_pins;  // m_tile_spr indices the current map uses: kept loaded while on it
	bool m_holiday_tiles_active = false;
	hb::shared::sprite::SpriteCollection m_effect_sprites;
	hb::shared::sprite::SpriteCollection m_item_sprites;	// Atlas: [0]=equip, [1]=ground, [2]=pack
	hb::shared::sprite::SpriteCollection m_equip_sprites;	// Per-item equipment sprites (indexed via equip_sprite::index)

	// Player: owned by Screen_OnGame (static). Raw pointer for gameplay access.
	CPlayer* m_player = nullptr;

	// Session data (login/character selection — exists before player)
	std::string m_account_name;
	std::string m_account_password;
	std::string m_selected_char_name;
	int m_selected_char_level = 0;
	char_creation_data m_new_char;

	std::unique_ptr<CMapData> m_map_data;
	hb::client::net_service m_net;   // the network thread and the game and login links (HH-0150)
	hb::client::net_link& game_link() { return m_net.game(); }
	hb::client::net_link& login_link() { return m_net.login(); }
	std::unique_ptr<effect_manager> m_effect_manager;
	std::array<std::unique_ptr<CMagic>, hb::shared::limits::MaxMagicType> m_magic_cfg_list;
	std::array<std::unique_ptr<CSkill>, hb::shared::limits::MaxSkillType> m_skill_cfg_list;
	std::string m_ex_id;

	std::array<std::unique_ptr<CCharInfo>, 4> m_char_list;
	/// <summary>Game message table loaded from contents/gamemsglist.txt; an empty entry is unset.</summary>
	/// <tags>game messages, text, contents</tags>
	std::array<std::string, game_limits::max_game_msgs> m_game_msg_list;


	std::vector<char> m_pending_login_packet;
	// Build-token clock state. The offset (server window minus ours) is learned from a ClockSkew reply and
	// lasts the session. m_login_resign rebuilds the last signed request with a new offset. The retry flag
	// allows one retry per request; a new request (set_pending_login_packet) clears it.
	std::int32_t m_build_window_offset = 0;
	bool m_clock_skew_retried = false;
	int m_login_port = 0;
	std::function<void(std::vector<char>&, std::int32_t)> m_login_resign;
	uint32_t m_time;
	uint32_t m_cur_time;
	uint32_t m_check_conn_time, m_check_spr_time, m_check_chat_time;
	uint32_t m_check_connection_time;
	hb::client::server_clock m_server_clock;   // The server's wall clock as the client estimates it (HH-0137)
	uint32_t m_restart_count_time = 0;
	uint32_t m_damaged_time;

	uint32_t m_monster_event_time;
	short m_monster_id;
	short m_event_x, m_event_y;

std::array<bool, hb::shared::limits::MaxItems> m_is_item_equipped{};
	bool m_is_server_changing = false;

	bool m_hide_local_cursor;
	bool m_mouse_initialized = false;
	bool m_screenshot_pending = false;
	cursor_art m_cursor_art;          // High-resolution cursor art; the only cursor art
	bool m_cursor_art_tried = false;  // Load is attempted once, on the first cursor draw
	std::unique_ptr<hb::client::panel_kit> m_panel_kit;   // Dialog panels and text buttons (get_panel_kit)
	std::unique_ptr<hb::client::copyright_notice> m_copyright_notice;   // Baked lines, released before the renderer (get_copyright_notice)
	std::unique_ptr<hb::client::hud_kit> m_hud_kit;       // The HUD action bar (get_hud_kit)

	bool m_force_disconn;

	uint32_t m_fps_time;
	int m_latency_ms;
	uint32_t m_last_net_msg_id;
	uint32_t m_last_net_msg_time;
	uint32_t m_last_net_msg_size;
	uint32_t m_last_net_recv_time;   // GameClock ms the packet being dispatched arrived, stamped on the network thread
	uint32_t m_last_npc_event_time;


	int m_total_char;
	short m_magic_short_cut;
	int m_accnt_year, m_accnt_month, m_accnt_day;
	int m_ip_year, m_ip_month, m_ip_day;

	short m_recent_short_cut;
	std::array<short, 6> m_short_cut{}; // Snoopy: 6 shortcuts

	int m_time_left_sec_account, m_time_left_sec_ip;
	int m_log_server_port, m_game_server_port;
	int m_net_lag_count;
	std::array<short, hb::shared::item::DEF_MAXITEMEQUIPPOS> m_item_equipment_status{};
	short m_mcx, m_mcy;
	int   m_casting_magic_type;
	short m_vdl_x, m_vdl_y;

	uint16_t m_comm_object_id;
	uint16_t m_last_attack_target_id;
	uint16_t m_enter_game_type;
	char m_item_order[hb::shared::limits::MaxItems];
	static constexpr int AmountStringMaxLen = 20;
	std::string m_amount_string;
	int m_restart_count = -1;   // -1: no restart countdown; 0 sends RequestRestart, so it must not start at 0 (HH-0281)

	// Overlay system state
	OverlayType m_active_overlay = OverlayType::None;
	char m_overlay_context;      // Which background screen (replaces m_msg[0] for overlay)
	char m_overlay_message;      // Message code (replaces m_msg[1] for overlay)
	uint32_t m_overlay_start_time;  // When overlay was shown

	char m_msg[200];
	std::string m_location;
	std::string m_cur_location;
	std::string m_mc_name;
	std::string m_map_name;
	std::string m_map_message;
	std::unordered_map<std::string, std::string> m_map_display_names;
	char m_map_index;
	char m_cur_focus, m_max_focus;
	char m_arrow_pressed;
	std::string m_log_server_addr;
	static constexpr int ChatMsgMaxLen = 64;
	std::string m_chat_msg;
	std::string m_backup_chat_msg;

	std::string m_world_server_name;
	direction m_menu_dir;
	char m_menu_dir_cnt, m_menu_frame;
	std::string m_name_ie;
	char m_loading;
	char m_discount;

	std::string m_status_map_name;
	std::string m_construct_map_name;
	std::string m_game_server_name; //  Gateway

	std::array<std::unique_ptr<CItem>, 5000> m_item_config_list;
	bool cache_process_item_config(char* data, uint32_t msg_size);
	bool cache_process_magic_config(char* data, uint32_t msg_size);
	bool cache_process_skill_config(char* data, uint32_t msg_size);
	bool cache_process_npc_config(char* data, uint32_t msg_size);
	bool cache_process_map_config(char* data, uint32_t msg_size);
	bool cache_process_balance_config(char* data, uint32_t msg_size);
	bool cache_process_color_palette(char* data, uint32_t msg_size);
	bool cache_process_attribute_types(char* data, uint32_t msg_size);

	std::array<hb::shared::render::Color, 256> m_color_palette{};
	bool m_color_palette_loaded = false;

	uint8_t m_prefix_multiplier[16]{};
	uint8_t m_secondary_multiplier[16]{};
	bool m_attribute_types_loaded = false;

	struct NpcConfig { short npcType = 0; std::string name; bool valid = false; };
	std::array<NpcConfig, hb::shared::limits::MaxNpcConfigs> m_npc_config_list{};   // indexed by npc_id
	int m_npc_configs_received = 0;
	int m_map_configs_received = 0;

	enum class ConfigRetryLevel : uint8_t { None = 0, CacheTried = 1, ServerRequested = 2, Failed = 3 };
	ConfigRetryLevel m_config_retry[5]{};  // indexed by ConfigCacheType (Items=0, Magic=1, Skills=2, Npcs=3, Maps=4)
	uint32_t m_config_request_time = 0;
	static constexpr uint32_t CONFIG_REQUEST_TIMEOUT_MS = 10000;

	bool m_init_data_ready = false;      // RESPONSE_INITDATA received, waiting for configs
	bool m_configs_ready = false;       // All configs loaded, safe to enter game

	bool ensure_config_loaded(int type);
	bool try_replay_cache_for_config(int type);
	void request_configs_from_server(bool items, bool magic, bool skills, bool npcs = false, bool maps = false, bool balance = false, bool color_palette = false, bool attribute_types = false);
	void check_configs_ready_and_enter_game();

	bool ensure_item_configs_loaded()  { return ensure_config_loaded(0); }
	bool ensure_magic_configs_loaded() { return ensure_config_loaded(1); }
	bool ensure_skill_configs_loaded() { return ensure_config_loaded(2); }
	bool ensure_npc_configs_loaded()   { return ensure_config_loaded(3); }

	hb::shared::geometry::GameRectangle m_player_rect, m_body_rect;

	short m_item_drop_id[25];
	bool m_item_drop;
	int  m_item_drop_cnt;

	std::string m_gate_map_name;
	bool m_illusion_mvt;

	// Entity render state (temporary state for currently rendered entity)
	CEntityRenderState m_entity_state;

	int   m_contribution_price;

	short m_max_stats;
	int m_max_level;
	int m_max_bank_items;
	int m_base_stat_value = 10;
	int m_max_creation_stat_value = 4;
	int m_creation_stat_points = 10;

	// Formula engine — populated from balance config cache (sent at login + validated at enter-game)
	hb::shared::formula_engine m_formula_engine;
};

