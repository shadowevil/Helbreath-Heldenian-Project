// screen_on_game_hotkeys.cpp: Hotkey dispatch and handlers for gameplay screen

#include "screen_on_game.h"
#include "game.h"
#include "client_items.h"
#include "event_list_manager.h"
#include "packet_send_helpers.h"

#include "text_input_manager.h"
#include "magic_casting_system.h"
#include "chat_manager.h"
#include "audio_manager.h"
#include "config_manager.h"
#include "hotkey_manager.h"
#include "dialog_box_chat_history.h"
#include "dialog_box_guide_map.h"
#include "dialog_box_item_drop_amount.h"
#include "inventory_manager.h"
#include "spectate_view.h"
#include "lan_eng.h"
#include "localization.h"
#include "global_def.h"
#include "input.h"
#include "ui_edges.h"
#include <format>
#include <string>
#include <string_view>

using namespace hb::shared::net;
namespace MouseButton = hb::shared::input::MouseButton;

/// <summary>True in the world (not on a loading or menu mode), where most hotkeys act.</summary>
static bool in_main_game()
{
	return GameModeManager::get_mode() == GameMode::MainGame;
}

/// <summary>Alt+F4: starts the logout countdown, as closing the window does.</summary>
/// <tags>logout, alt+f4, fixed key</tags>
static void start_window_logout(Screen_OnGame& screen, CGame& game)
{
	if (!in_main_game() || game.m_force_disconn || (Screen_OnGame::effect_refuses_window_close && !screen.logout_refusal().empty()))
		return;
	if (screen.m_logout_count == -1) screen.m_logout_by_window = true;
#ifdef _DEBUG
	if (screen.m_logout_count == -1 || screen.m_logout_count > 2)
	{
		screen.m_logout_count = 1;
		screen.m_logout_count_time = GameClock::get_time_ms();
	}
#else
	if (screen.m_logout_count == -1 || screen.m_logout_count > 11)
	{
		screen.m_logout_count = 11;
		screen.m_logout_count_time = GameClock::get_time_ms();
	}
#endif
}

/// <summary>Registers every action's handler with HotkeyManager; each action's key and trigger come from the binding
/// table (hotkey_bindings.h). Called again after a rebind on the Hotkeys page.</summary>
/// <tags>hotkey, registration, key binding</tags>
/// <remarks>The modifier checks the old handlers made are the table's now, and HotkeyManager blocks every action while
/// typing (d-178); the game-mode checks stay here.</remarks>
void Screen_OnGame::register_hotkeys()
{
	namespace hotkey_action = hb::client::hotkey_action;
	auto& hotkeys = HotkeyManager::get();
	hotkeys.clear();

	const auto toggle = [this](DialogBoxId::Type id)
	{
		return [this, id] { get_dialog_box_manager().toggle_dialog_box(id); };
	};
	const auto in_game_toggle = [this](DialogBoxId::Type id)
	{
		return [this, id]
		{
			if (in_main_game())
				get_dialog_box_manager().toggle_dialog_box(id);
		};
	};
	const auto toggle_help = [this]
	{
		if (get_dialog_box_manager().is_enabled(DialogBoxId::Help) == false)
			get_dialog_box_manager().enable_dialog_box(DialogBoxId::Help, 0, 0, 0);
		else
		{
			get_dialog_box_manager().disable_dialog_box(DialogBoxId::Help);
			get_dialog_box_manager().disable_dialog_box(DialogBoxId::Text);
		}
	};
	const auto zoom_map = [this](int step)
	{
		return [this, step] { get_dialog_box_manager().get_dialog_as<DialogBox_GuideMap>(DialogBoxId::GuideMap)->step_zoom(step); };
	};
	// A gameplay action does nothing while spectating: the GM watches and must not act (HH-0679, d-181); windows still open
	const auto gameplay = [](auto action)
	{
		return [action]
		{
			if (!hb::client::spectate::is_active())
				action();
		};
	};

	// Windows
	hotkeys.register_hotkey(hotkey_action::help, toggle_help);
	hotkeys.register_hotkey(hotkey_action::help_alt, [toggle_help]
	{
		if (in_main_game())
			toggle_help();
	});
	hotkeys.register_hotkey(hotkey_action::character, toggle(DialogBoxId::CharacterInfo));
	hotkeys.register_hotkey(hotkey_action::inventory, toggle(DialogBoxId::Inventory));
	hotkeys.register_hotkey(hotkey_action::magic, toggle(DialogBoxId::Magic));
	hotkeys.register_hotkey(hotkey_action::skills, toggle(DialogBoxId::Skill));
	hotkeys.register_hotkey(hotkey_action::chat_history, toggle(DialogBoxId::ChatHistory));
	hotkeys.register_hotkey(hotkey_action::system_menu, toggle(DialogBoxId::SystemMenu));
	hotkeys.register_hotkey(hotkey_action::system_menu_alt, toggle(DialogBoxId::SystemMenu));
	hotkeys.register_hotkey(hotkey_action::system_menu_alt2, in_game_toggle(DialogBoxId::SystemMenu));
	hotkeys.register_hotkey(hotkey_action::guide_map, in_game_toggle(DialogBoxId::GuideMap));

	// Combat and magic
	hotkeys.register_hotkey(hotkey_action::shortcut_f2, gameplay([this] { hb::client::use_shortcut(m_game, 2); }));
	hotkeys.register_hotkey(hotkey_action::shortcut_f3, gameplay([this] { hb::client::use_shortcut(m_game, 3); }));
	hotkeys.register_hotkey(hotkey_action::cast_magic, gameplay([this]
	{
		if (in_main_game())
			magic_casting_system::get().begin_cast(m_game->m_magic_short_cut);
	}));
	// Magic circles 1-10 open the Magic dialog on that circle (type 1 = explicit circle selection)
	for (int circle = 0; circle < 10; circle++)
	{
		hotkeys.register_hotkey(static_cast<hotkey_action::type>(hotkey_action::magic_circle_1 + circle), [this, circle]
		{
			if (in_main_game())
				get_dialog_box_manager().enable_dialog_box(DialogBoxId::Magic, 1, circle, 0);
		});
	}
	hotkeys.register_hotkey(hotkey_action::special_ability, gameplay([this] { hotkey_special_ability(); }));
	hotkeys.register_hotkey(hotkey_action::combat_mode, gameplay([this] { hotkey_tab_toggle_combat(); }));
	hotkeys.register_hotkey(hotkey_action::safe_attack, gameplay([this]
	{
		if (in_main_game())
			m_game->send_game_packet(hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(CommonType::ToggleSafeAttackMode));
	}));
	hotkeys.register_hotkey(hotkey_action::force_attack, gameplay([this] { hotkey_toggle_force_attack(); }));
	hotkeys.register_hotkey(hotkey_action::health_potion, gameplay([this] { hotkey_use_health_potion(); }));
	hotkeys.register_hotkey(hotkey_action::mana_potion, gameplay([this] { hotkey_use_mana_potion(); }));

	// Interface
	hotkeys.register_hotkey(hotkey_action::transparency, [] { config_manager::get().toggle_dialog_transparency(); });
	hotkeys.register_hotkey(hotkey_action::transparency_alt, []
	{
		if (in_main_game())
			config_manager::get().toggle_dialog_transparency();
	});
	hotkeys.register_hotkey(hotkey_action::detail_level, [this] { hotkey_cycle_detail_level(); });
	hotkeys.register_hotkey(hotkey_action::sound_toggle, [this] { hotkey_toggle_sound_and_music(); });
	hotkeys.register_hotkey(hotkey_action::running_mode, []
	{
		if (!in_main_game())
			return;
		const bool running = !config_manager::get().is_running_mode_enabled();
		config_manager::get().set_running_mode_enabled(running);
		event_list_manager::get().add_event(hb::client::tr(running ? "notice.hotkey.movement.running" : "notice.hotkey.movement.walking"), 10);
	});
	hotkeys.register_hotkey(hotkey_action::map_zoom_in, zoom_map(1));
	hotkeys.register_hotkey(hotkey_action::map_zoom_in_alt, zoom_map(1));
	hotkeys.register_hotkey(hotkey_action::map_zoom_out, zoom_map(-1));
	hotkeys.register_hotkey(hotkey_action::map_zoom_out_alt, zoom_map(-1));
	hotkeys.register_hotkey(hotkey_action::whisper_target, [this] { hotkey_whisper_target(); });
	hotkeys.register_hotkey(hotkey_action::recall_chat, [this] { hotkey_load_backup_chat(); });
	// CGame::handle_key_up takes the screenshot on every screen; registered here only so its key's press is its own
	hotkeys.register_hotkey(hotkey_action::screenshot, nullptr);
#ifdef DEF_CLAUDE_TESTING
	// Debug builds only: the debug menu (HH-0204)
	hotkeys.register_hotkey(hotkey_action::debug_menu, in_game_toggle(DialogBoxId::DebugMenu));
#endif
}

bool Screen_OnGame::on_key_up(KeyCode key)
{
	if (!world_ready()) return false;

	HotkeyManager::get().handle_key_up(key);
	return true;
}

/// <summary>A press: Alt+F4 first, then the bound actions (HotkeyManager), then the fixed keys (Esc, the arrows, Enter to chat).</summary>
/// <tags>hotkey, dispatch, fixed keys</tags>
bool Screen_OnGame::on_key_down(KeyCode key)
{
	if (!world_ready()) return false;

	// A held key's auto-repeat acts only for the potions (HotkeyManager's cooldown)
	const bool first_press = hb::shared::input::is_key_pressed(key);
	if (first_press && key == KeyCode::F4 && hb::shared::input::is_alt_down())
	{
		start_window_logout(*this, *m_game);
		return true;
	}
	if (HotkeyManager::get().handle_key_down(key) || !first_press)
		return true;

	switch (key) {
	case KeyCode::Escape:
		hotkey_escape();
		break;
	case KeyCode::Up:
		hotkey_whisper_cycle_up();
		break;
	case KeyCode::Down:
		hotkey_whisper_cycle_down();
		break;
	case KeyCode::Right:
		m_game->m_arrow_pressed = 2;
		break;
	case KeyCode::Left:
		m_game->m_arrow_pressed = 4;
		break;
	case KeyCode::Enter:
		// Only Enter starts chat input, not every key press
		if (in_main_game() && !hb::shared::input::is_ctrl_down() && !text_input_manager::get().is_active() && !hb::shared::input::is_alt_down())
		{
			text_input_manager::get().start_input(hb::client::chat_input_x(), CHAT_INPUT_Y(), CGame::ChatMsgMaxLen, m_game->m_chat_msg);
			text_input_manager::get().set_chat_background(true);
			text_input_manager::get().clear_input();
		}
		break;
	default:
		break;
	}
	return true;
}

void Screen_OnGame::hotkey_use_health_potion()
{
	if (m_game->m_player->m_hp <= 0) return;
	if (m_item_using_status == true)
	{
		event_list_manager::get().add_event(hb::client::tr("notice.potion.red.item_in_use"), 10);
		return;
	}
	if (!item_use_ready()) return; // within 100 ms of the last use's reply: the server would drop it (d-076)
	if (get_dialog_box_manager().is_enabled(DialogBoxId::Exchange) == true)
	{
		event_list_manager::get().add_event(hb::client::tr("notice.potion.red.exchange_active"), 10);
		return;
	}
	for (int i = 0; i < hb::shared::limits::MaxItems; i++)
	{
		if ((m_game->m_player->m_item_list[i] != 0) && (!inventory_manager::get().is_locked(i)))
		{
			CItem* cfg = hb::client::get_item_config(m_game, m_game->m_player->m_item_list[i]->m_id_num);
			if (cfg && cfg->get_item_type() == hb::shared::item::item_type::consumable && cfg->get_item_effect_type() == hb::shared::item::ItemEffectType::HP)
			{
				{
					auto pkt = hb::net::make_common_request<hb::net::PacketRequestUseItem>(CommonType::ReqUseItem);
					pkt.item_index = static_cast<uint8_t>(i);
					pkt.dest_item_index = -1;
					m_game->send_game_packet(pkt);
				}
				inventory_manager::get().lock_item(i);
				m_item_using_status = true;
				return;
			}
		}
	}
}

void Screen_OnGame::hotkey_use_mana_potion()
{
	if (m_game->m_player->m_hp <= 0) return;
	if (m_item_using_status == true)
	{
		event_list_manager::get().add_event(hb::client::tr("notice.potion.blue.item_in_use"), 10);
		return;
	}
	if (!item_use_ready()) return; // within 100 ms of the last use's reply: the server would drop it (d-076)
	if (get_dialog_box_manager().is_enabled(DialogBoxId::Exchange) == true)
	{
		event_list_manager::get().add_event(hb::client::tr("notice.potion.blue.exchange_active"), 10);
		return;
	}
	for (int i = 0; i < hb::shared::limits::MaxItems; i++)
	{
		if ((m_game->m_player->m_item_list[i] != 0) && (!inventory_manager::get().is_locked(i)))
		{
			CItem* cfg = hb::client::get_item_config(m_game, m_game->m_player->m_item_list[i]->m_id_num);
			if (cfg && cfg->get_item_type() == hb::shared::item::item_type::consumable && cfg->get_item_effect_type() == hb::shared::item::ItemEffectType::MP)
			{
				{
					auto pkt = hb::net::make_common_request<hb::net::PacketRequestUseItem>(CommonType::ReqUseItem);
					pkt.item_index = static_cast<uint8_t>(i);
					pkt.dest_item_index = -1;
					m_game->send_game_packet(pkt);
				}
				inventory_manager::get().lock_item(i);
				m_item_using_status = true;
				return;
			}
		}
	}
}

void Screen_OnGame::hotkey_tab_toggle_combat()
{
	if (GameModeManager::get_mode() == GameMode::MainGame)
	{
		if (hb::shared::input::is_shift_down())
		{
			m_game->m_cur_focus--;
			if (m_game->m_cur_focus < 1) m_game->m_cur_focus = m_game->m_max_focus;
		}
		else
		{
			m_game->m_cur_focus++;
			if (m_game->m_cur_focus > m_game->m_max_focus) m_game->m_cur_focus = 1;
		}
		m_game->send_game_packet(hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(CommonType::ToggleCombatMode));
	}
}

void Screen_OnGame::hotkey_escape()
{
	if (GameModeManager::get_mode() == GameMode::MainGame)
	{
		// Cancel active chat input
		if (text_input_manager::get().is_active())
		{
			m_game->m_chat_msg.clear();
			text_input_manager::get().end_input();
			return;
		}

		if (m_logout_count != -1) {
			if (m_game->m_force_disconn == false) {
				m_logout_count = -1;
				event_list_manager::get().add_event(hb::client::tr("notice.logout.countdown_stopped"), 10);
			}
		}
		if (m_is_get_pointing_mode == true) {
			m_is_get_pointing_mode = false;
			event_list_manager::get().add_event(hb::client::tr("notice.action.canceled"), 10);
		}
		m_is_f1_help_window_enabled = false;
	}
}

void Screen_OnGame::hotkey_special_ability()
{
	int i = 0;
	uint32_t time = GameClock::get_time_ms();
	if (GameModeManager::get_mode() != GameMode::MainGame) return;
	if (m_game->m_player->m_is_special_ability_enabled == true)
	{
		if (m_game->m_player->m_special_ability_type != 0) {
			m_game->send_game_packet(hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(CommonType::RequestActivateSpecAbility));
			m_game->m_player->m_is_special_ability_enabled = false;
		}
		else event_list_manager::get().add_event(hb::client::tr("notice.hotkey.ability.no_item_equipped"), 10);
	}
	else {
		if (m_game->m_player->m_special_ability_type == 0) event_list_manager::get().add_event(hb::client::tr("notice.hotkey.ability.no_item_equipped"), 10);
		else {
			std::string G_cTxt;
			if (m_game->m_player->m_playerAppearance.effect_type != 0) {
				event_list_manager::get().add_event(hb::client::tr("notice.hotkey.ability.already_active"), 10);
				return;
			}

			i = (time - m_special_ability_setting_time) / 1000;
			i = m_game->m_player->m_special_ability_time_left_sec - i;
			if (i < 0) i = 0;

			if (i < 60) {
				switch (m_game->m_player->m_special_ability_type) {
				case 1: G_cTxt = hb::client::localization::get().count("notice.hotkey.ability.halve_enemy_hp.cooldown_seconds", i); break;
				case 2: G_cTxt = hb::client::localization::get().count("notice.hotkey.ability.freeze_enemy.cooldown_seconds", i); break;
				case 3: G_cTxt = hb::client::localization::get().count("notice.hotkey.ability.paralyze_enemy.cooldown_seconds", i); break;
				case 4: G_cTxt = hb::client::localization::get().count("notice.hotkey.ability.instant_kill.cooldown_seconds", i); break;
				case 5: G_cTxt = hb::client::localization::get().count("notice.hotkey.ability.steal_enemy_hp.cooldown_seconds", i); break;
				case 50:G_cTxt = hb::client::localization::get().count("notice.hotkey.ability.exhaust_enemy_weapon.cooldown_seconds", i); break;
				case 51:G_cTxt = hb::client::localization::get().count("notice.hotkey.ability.block_physical_attacks.cooldown_seconds", i); break;
				case 52:G_cTxt = hb::client::localization::get().count("notice.hotkey.ability.untouchable.cooldown_seconds", i); break;
				}
			}
			else {
				switch (m_game->m_player->m_special_ability_type) {
				case 1: G_cTxt = hb::client::localization::get().count("notice.hotkey.ability.halve_enemy_hp.cooldown_minutes", i / 60); break;
				case 2: G_cTxt = hb::client::localization::get().count("notice.hotkey.ability.freeze_enemy.cooldown_minutes", i / 60); break;
				case 3: G_cTxt = hb::client::localization::get().count("notice.hotkey.ability.paralyze_enemy.cooldown_minutes", i / 60); break;
				case 4: G_cTxt = hb::client::localization::get().count("notice.hotkey.ability.instant_kill.cooldown_minutes", i / 60); break;
				case 5: G_cTxt = hb::client::localization::get().count("notice.hotkey.ability.steal_enemy_hp.cooldown_minutes", i / 60); break;
				case 50:G_cTxt = hb::client::localization::get().count("notice.hotkey.ability.exhaust_enemy_weapon.cooldown_minutes", i / 60); break;
				case 51:G_cTxt = hb::client::localization::get().count("notice.hotkey.ability.block_physical_attacks.cooldown_minutes", i / 60); break;
				case 52:G_cTxt = hb::client::localization::get().count("notice.hotkey.ability.untouchable.cooldown_minutes", i / 60); break;
				}
			}
			event_list_manager::get().add_event(G_cTxt.c_str(), 10);
		}
	}
}

void Screen_OnGame::hotkey_load_backup_chat()
{
	if ((get_dialog_box_manager().is_enabled(DialogBoxId::ItemDropExternal) == true) && (get_dialog_box_manager().get_dialog_as<DialogBox_ItemDropAmount>(DialogBoxId::ItemDropExternal)->m_mode == DialogBox_ItemDropAmount::mode::input) && (get_dialog_box_manager().get_top_id() == DialogBoxId::ItemDropExternal))
	{
		return;
	}
	if ((m_game->m_backup_chat_msg[0] != '!') && (m_game->m_backup_chat_msg[0] != '~') && (m_game->m_backup_chat_msg[0] != '^') &&
		(m_game->m_backup_chat_msg[0] != '@'))
	{
		m_game->m_chat_msg = m_game->m_backup_chat_msg;
		text_input_manager::get().start_input(hb::client::chat_input_x(), CHAT_INPUT_Y(), CGame::ChatMsgMaxLen, m_game->m_chat_msg);
		text_input_manager::get().set_chat_background(true);
	}
}

void Screen_OnGame::hotkey_whisper_cycle_up()
{
	m_game->m_arrow_pressed = 1;
	if (GameModeManager::get_mode() == GameMode::MainGame)
	{
		ChatManager::get().cycle_whisper_up();
		int idx = ChatManager::get().get_whisper_index();
		const std::string* name = ChatManager::get().get_whisper_target_name(idx);
		if (name != nullptr) {
			text_input_manager::get().end_input();
			m_game->m_chat_msg = std::format("/to {}", *name);
			text_input_manager::get().start_input(hb::client::chat_input_x(), CHAT_INPUT_Y(), CGame::ChatMsgMaxLen, m_game->m_chat_msg);
			text_input_manager::get().set_chat_background(true);
		}
	}
}

void Screen_OnGame::hotkey_whisper_cycle_down()
{
	m_game->m_arrow_pressed = 3;
	if (GameModeManager::get_mode() == GameMode::MainGame)
	{
		ChatManager::get().cycle_whisper_down();
		int idx = ChatManager::get().get_whisper_index();
		const std::string* name = ChatManager::get().get_whisper_target_name(idx);
		if (name != nullptr) {
			text_input_manager::get().end_input();
			m_game->m_chat_msg = std::format("/to {}", *name);
			text_input_manager::get().start_input(hb::client::chat_input_x(), CHAT_INPUT_Y(), CGame::ChatMsgMaxLen, m_game->m_chat_msg);
			text_input_manager::get().set_chat_background(true);
		}
	}
}

void Screen_OnGame::hotkey_toggle_force_attack()
{
	if (GameModeManager::get_mode() != GameMode::MainGame)
		return;
	if (m_game->m_player->m_force_attack)
	{
		m_game->m_player->m_force_attack = false;
		event_list_manager::get().add_event(hb::client::tr("notice.hotkey.auto_attack.disabled"), 10);
	}
	else
	{
		m_game->m_player->m_force_attack = true;
		event_list_manager::get().add_event(hb::client::tr("notice.hotkey.auto_attack.enabled"), 10);
	}
}

void Screen_OnGame::hotkey_cycle_detail_level()
{
	if (GameModeManager::get_mode() != GameMode::MainGame)
		return;
	int detailLevel = config_manager::get().get_detail_level();
	detailLevel++;
	if (detailLevel > 2) detailLevel = 0;
	config_manager::get().set_detail_level(detailLevel);
	switch (detailLevel) {
	case 0:
		event_list_manager::get().add_event(hb::client::tr("notice.hotkey.detail.low"), 10);
		break;
	case 1:
		event_list_manager::get().add_event(hb::client::tr("notice.hotkey.detail.medium"), 10);
		break;
	case 2:
		event_list_manager::get().add_event(hb::client::tr("notice.hotkey.detail.high"), 10);
		break;
	}
}

void Screen_OnGame::hotkey_toggle_sound_and_music()
{
	if (GameModeManager::get_mode() != GameMode::MainGame)
		return;
	if (audio_manager::get().is_music_enabled())
	{
		audio_manager::get().set_music_enabled(false);
		config_manager::get().set_music_enabled(false);
		audio_manager::get().stop_music();
		event_list_manager::get().add_event(hb::client::tr("notice.hotkey.music.disabled"), 10);
		return;
	}
	if (audio_manager::get().is_sound_enabled())
	{
		audio_manager::get().stop_sound(sound_type::effect, 38);
		audio_manager::get().set_sound_enabled(false);
		config_manager::get().set_sound_enabled(false);
		event_list_manager::get().add_event(hb::client::tr("notice.hotkey.sound.disabled"), 10);
		return;
	}
	if (audio_manager::get().is_sound_available())
	{
		audio_manager::get().set_music_enabled(true);
		config_manager::get().set_music_enabled(true);
		event_list_manager::get().add_event(hb::client::tr("notice.hotkey.music.enabled"), 10);
	}
	if (audio_manager::get().is_sound_available())
	{
		audio_manager::get().set_sound_enabled(true);
		config_manager::get().set_sound_enabled(true);
		event_list_manager::get().add_event(hb::client::tr("notice.hotkey.sound.enabled"), 10);
	}
	hb::client::start_bgm(m_game);
}

void Screen_OnGame::hotkey_whisper_target()
{
	if (GameModeManager::get_mode() != GameMode::MainGame)
		return;
	std::string tempid;

	char lb, rb;
	short sX, sY, mouse_x, mouse_y, z;
	sX = get_dialog_box_manager().get_dialog_box(DialogBoxId::ChatHistory)->m_x;
	sY = get_dialog_box_manager().get_dialog_box(DialogBoxId::ChatHistory)->m_y;
	mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	z = static_cast<short>(hb::shared::input::get_mouse_wheel_delta());
	lb = hb::shared::input::is_mouse_button_down(MouseButton::Left) ? 1 : 0;
	rb = hb::shared::input::is_mouse_button_down(MouseButton::Right) ? 1 : 0;
	if (get_dialog_box_manager().is_enabled(DialogBoxId::ChatHistory) == true && (mouse_x >= sX + 20) && (mouse_x <= sX + 360) && (mouse_y >= sY + 35) && (mouse_y <= sY + 139))
	{
		int i = (139 - mouse_y + sY) / 13;
		int msg_idx = i + get_dialog_box_manager().get_dialog_as<DialogBox_ChatHistory>(DialogBoxId::ChatHistory)->m_scroll_position;
		const hb::client::chat_line* chat_msg = ChatManager::get().get_message(msg_idx);
		if (chat_msg == nullptr) return;
		if (chat_msg->text.starts_with(' ')) { i++; chat_msg = ChatManager::get().get_message(i + get_dialog_box_manager().get_dialog_as<DialogBox_ChatHistory>(DialogBoxId::ChatHistory)->m_scroll_position); }
		if (chat_msg == nullptr) return;
		std::string_view sender = std::string_view(chat_msg->text).substr(0, 63);
		sender = sender.substr(0, sender.find(':'));
		tempid = std::format("/to {}", sender);
		hb::client::send_chat_message(m_game, tempid.c_str());
	}
	else if (m_game->m_entity_state.is_player() && (!m_game->m_entity_state.m_name.empty()) && (m_ilusion_owner_h == 0)
		&& ((m_is_crusade_mode == false) || !IsHostile(m_game->m_entity_state.m_status.relationship)))
	{
		tempid = std::format("/to {}", m_game->m_entity_state.m_name);
		hb::client::send_chat_message(m_game, tempid.c_str());
	}
	else
	{
		text_input_manager::get().end_input();
		m_game->m_chat_msg = "/to ";
		text_input_manager::get().start_input(hb::client::chat_input_x(), CHAT_INPUT_Y(), CGame::ChatMsgMaxLen, m_game->m_chat_msg);
		text_input_manager::get().set_chat_background(true);
	}
}
