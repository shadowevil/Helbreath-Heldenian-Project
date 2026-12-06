#include "hotkey_bindings.h"
#include "config_manager.h"
#include "game_mode_manager.h"
#include "localization.h"
#include <algorithm>
#include <map>
#include <utility>

namespace hb::client
{
	constexpr key_combo bare(KeyCode key)
	{
		return key_combo{key, false, false, false};
	}

	constexpr key_combo with_ctrl(KeyCode key)
	{
		return key_combo{key, true, false, false};
	}

	// What each key did before this table (screen_on_game_hotkeys.cpp's switch and Ctrl registrations): the default
	// key and the trigger are the old ones. While typing every action is blocked (d-178, HotkeyManager)
	constexpr hotkey_trigger::type down = hotkey_trigger::key_down;
	constexpr hotkey_trigger::type up = hotkey_trigger::key_up;

	constexpr std::array<hotkey_info, hotkey_action::count> hotkey_table{{
		// id, label key, group, default, trigger, auto-repeat, Ctrl assigns, Shift variant
		{"help", "ui.system_menu.hotkeys.action.help", hotkey_group::windows, bare(KeyCode::F1), down, false, false, false},
		{"help_alt", "ui.system_menu.hotkeys.action.help_alt", hotkey_group::windows, with_ctrl(KeyCode::H), up, false, false, false},
		{"character", "ui.system_menu.hotkeys.action.character", hotkey_group::windows, bare(KeyCode::F5), down, false, false, false},
		{"inventory", "ui.system_menu.hotkeys.action.inventory", hotkey_group::windows, bare(KeyCode::F6), down, false, false, false},
		{"magic", "ui.system_menu.hotkeys.action.magic", hotkey_group::windows, bare(KeyCode::F7), down, false, false, false},
		{"skills", "ui.system_menu.hotkeys.action.skills", hotkey_group::windows, bare(KeyCode::F8), down, false, false, false},
		{"chat_history", "ui.system_menu.hotkeys.action.chat_history", hotkey_group::windows, bare(KeyCode::F9), down, false, false, false},
		{"system_menu", "ui.system_menu.hotkeys.action.system_menu", hotkey_group::windows, bare(KeyCode::F10), down, false, false, false},
		{"system_menu_alt", "ui.system_menu.hotkeys.action.system_menu_alt", hotkey_group::windows, bare(KeyCode::F12), down, false, false, false},
		{"system_menu_alt2", "ui.system_menu.hotkeys.action.system_menu_alt2", hotkey_group::windows, with_ctrl(KeyCode::X), up, false, false, false},
		{"guide_map", "ui.system_menu.hotkeys.action.guide_map", hotkey_group::windows, with_ctrl(KeyCode::M), up, false, false, false},
		{"shortcut_f2", "ui.system_menu.hotkeys.action.shortcut_f2", hotkey_group::combat, bare(KeyCode::F2), down, false, true, false},
		{"shortcut_f3", "ui.system_menu.hotkeys.action.shortcut_f3", hotkey_group::combat, bare(KeyCode::F3), down, false, true, false},
		{"cast_magic", "ui.system_menu.hotkeys.action.cast_magic", hotkey_group::combat, bare(KeyCode::F4), down, false, false, false},
		{"magic_circle_1", "ui.system_menu.hotkeys.action.magic_circle_1", hotkey_group::combat, with_ctrl(KeyCode::Num1), down, false, false, false},
		{"magic_circle_2", "ui.system_menu.hotkeys.action.magic_circle_2", hotkey_group::combat, with_ctrl(KeyCode::Num2), down, false, false, false},
		{"magic_circle_3", "ui.system_menu.hotkeys.action.magic_circle_3", hotkey_group::combat, with_ctrl(KeyCode::Num3), down, false, false, false},
		{"magic_circle_4", "ui.system_menu.hotkeys.action.magic_circle_4", hotkey_group::combat, with_ctrl(KeyCode::Num4), down, false, false, false},
		{"magic_circle_5", "ui.system_menu.hotkeys.action.magic_circle_5", hotkey_group::combat, with_ctrl(KeyCode::Num5), down, false, false, false},
		{"magic_circle_6", "ui.system_menu.hotkeys.action.magic_circle_6", hotkey_group::combat, with_ctrl(KeyCode::Num6), down, false, false, false},
		{"magic_circle_7", "ui.system_menu.hotkeys.action.magic_circle_7", hotkey_group::combat, with_ctrl(KeyCode::Num7), down, false, false, false},
		{"magic_circle_8", "ui.system_menu.hotkeys.action.magic_circle_8", hotkey_group::combat, with_ctrl(KeyCode::Num8), down, false, false, false},
		{"magic_circle_9", "ui.system_menu.hotkeys.action.magic_circle_9", hotkey_group::combat, with_ctrl(KeyCode::Num9), down, false, false, false},
		{"magic_circle_10", "ui.system_menu.hotkeys.action.magic_circle_10", hotkey_group::combat, with_ctrl(KeyCode::Num0), down, false, false, false},
		{"special_ability", "ui.system_menu.hotkeys.action.special_ability", hotkey_group::combat, bare(KeyCode::PageUp), down, false, false, false},
		{"combat_mode", "ui.system_menu.hotkeys.action.combat_mode", hotkey_group::combat, bare(KeyCode::Tab), down, false, false, true},
		{"safe_attack", "ui.system_menu.hotkeys.action.safe_attack", hotkey_group::combat, bare(KeyCode::Home), down, false, false, false},
		{"force_attack", "ui.system_menu.hotkeys.action.force_attack", hotkey_group::combat, with_ctrl(KeyCode::A), up, false, false, false},
		{"health_potion", "ui.system_menu.hotkeys.action.health_potion", hotkey_group::combat, bare(KeyCode::Insert), down, true, false, false},
		{"mana_potion", "ui.system_menu.hotkeys.action.mana_potion", hotkey_group::combat, bare(KeyCode::Delete), down, true, false, false},
		{"transparency", "ui.system_menu.hotkeys.action.transparency", hotkey_group::interface_options, bare(KeyCode::F11), down, false, false, false},
		{"transparency_alt", "ui.system_menu.hotkeys.action.transparency_alt", hotkey_group::interface_options, with_ctrl(KeyCode::W), up, false, false, false},
		{"detail_level", "ui.system_menu.hotkeys.action.detail_level", hotkey_group::interface_options, with_ctrl(KeyCode::D), up, false, false, false},
		{"sound_toggle", "ui.system_menu.hotkeys.action.sound_toggle", hotkey_group::interface_options, with_ctrl(KeyCode::S), up, false, false, false},
		{"running_mode", "ui.system_menu.hotkeys.action.running_mode", hotkey_group::interface_options, with_ctrl(KeyCode::R), up, false, false, false},
		{"map_zoom_in", "ui.system_menu.hotkeys.action.map_zoom_in", hotkey_group::interface_options, bare(KeyCode::NumpadAdd), down, false, false, false},
		{"map_zoom_in_alt", "ui.system_menu.hotkeys.action.map_zoom_in_alt", hotkey_group::interface_options, bare(KeyCode::Equal), down, false, false, false},
		{"map_zoom_out", "ui.system_menu.hotkeys.action.map_zoom_out", hotkey_group::interface_options, bare(KeyCode::NumpadSubtract), down, false, false, false},
		{"map_zoom_out_alt", "ui.system_menu.hotkeys.action.map_zoom_out_alt", hotkey_group::interface_options, bare(KeyCode::Hyphen), down, false, false, false},
		{"whisper_target", "ui.system_menu.hotkeys.action.whisper_target", hotkey_group::interface_options, with_ctrl(KeyCode::T), up, false, false, false},
		{"recall_chat", "ui.system_menu.hotkeys.action.recall_chat", hotkey_group::interface_options, bare(KeyCode::End), down, false, false, false},
		{"screenshot", "ui.system_menu.hotkeys.action.screenshot", hotkey_group::interface_options, bare(KeyCode::PrintScreen), up, false, false, false},
#ifdef DEF_CLAUDE_TESTING
		{"debug_menu", "ui.system_menu.hotkeys.action.debug_menu", hotkey_group::interface_options, key_combo{KeyCode::D, true, true, false}, up, false, false, false},
#endif
	}};

	const hotkey_info& hotkey_info_of(hotkey_action::type action)
	{
		return hotkey_table[action];
	}

	/// <summary>A bindable key: its stored name and, for keys not shown by that name, its localization key.</summary>
	struct key_name_entry
	{
		KeyCode key;
		std::string_view name;
		std::string_view label_key;   // "" = shown as its name (letters, digits, F1-F12)
	};

	constexpr key_name_entry key_names[] = {
		{KeyCode::A, "A", ""}, {KeyCode::B, "B", ""}, {KeyCode::C, "C", ""}, {KeyCode::D, "D", ""}, {KeyCode::E, "E", ""},
		{KeyCode::F, "F", ""}, {KeyCode::G, "G", ""}, {KeyCode::H, "H", ""}, {KeyCode::I, "I", ""}, {KeyCode::J, "J", ""},
		{KeyCode::K, "K", ""}, {KeyCode::L, "L", ""}, {KeyCode::M, "M", ""}, {KeyCode::N, "N", ""}, {KeyCode::O, "O", ""},
		{KeyCode::P, "P", ""}, {KeyCode::Q, "Q", ""}, {KeyCode::R, "R", ""}, {KeyCode::S, "S", ""}, {KeyCode::T, "T", ""},
		{KeyCode::U, "U", ""}, {KeyCode::V, "V", ""}, {KeyCode::W, "W", ""}, {KeyCode::X, "X", ""}, {KeyCode::Y, "Y", ""},
		{KeyCode::Z, "Z", ""},
		{KeyCode::Num0, "0", ""}, {KeyCode::Num1, "1", ""}, {KeyCode::Num2, "2", ""}, {KeyCode::Num3, "3", ""},
		{KeyCode::Num4, "4", ""}, {KeyCode::Num5, "5", ""}, {KeyCode::Num6, "6", ""}, {KeyCode::Num7, "7", ""},
		{KeyCode::Num8, "8", ""}, {KeyCode::Num9, "9", ""},
		{KeyCode::F1, "F1", ""}, {KeyCode::F2, "F2", ""}, {KeyCode::F3, "F3", ""}, {KeyCode::F4, "F4", ""},
		{KeyCode::F5, "F5", ""}, {KeyCode::F6, "F6", ""}, {KeyCode::F7, "F7", ""}, {KeyCode::F8, "F8", ""},
		{KeyCode::F9, "F9", ""}, {KeyCode::F10, "F10", ""}, {KeyCode::F11, "F11", ""}, {KeyCode::F12, "F12", ""},
		{KeyCode::PrintScreen, "PrintScreen", "ui.system_menu.hotkeys.key.print_screen"},
		{KeyCode::Insert, "Insert", "ui.system_menu.hotkeys.key.insert"},
		{KeyCode::Delete, "Delete", "ui.system_menu.hotkeys.key.delete"},
		{KeyCode::Home, "Home", "ui.system_menu.hotkeys.key.home"},
		{KeyCode::End, "End", "ui.system_menu.hotkeys.key.end"},
		{KeyCode::PageUp, "PageUp", "ui.system_menu.hotkeys.key.page_up"},
		{KeyCode::PageDown, "PageDown", "ui.system_menu.hotkeys.key.page_down"},
		{KeyCode::Tab, "Tab", "ui.system_menu.hotkeys.key.tab"},
		{KeyCode::Space, "Space", "ui.system_menu.hotkeys.key.space"},
		{KeyCode::Escape, "Escape", "ui.system_menu.hotkeys.key.escape"},
		{KeyCode::Enter, "Enter", "ui.system_menu.hotkeys.key.enter"},
		{KeyCode::Numpad0, "Numpad0", "ui.system_menu.hotkeys.key.numpad_0"},
		{KeyCode::Numpad1, "Numpad1", "ui.system_menu.hotkeys.key.numpad_1"},
		{KeyCode::Numpad2, "Numpad2", "ui.system_menu.hotkeys.key.numpad_2"},
		{KeyCode::Numpad3, "Numpad3", "ui.system_menu.hotkeys.key.numpad_3"},
		{KeyCode::Numpad4, "Numpad4", "ui.system_menu.hotkeys.key.numpad_4"},
		{KeyCode::Numpad5, "Numpad5", "ui.system_menu.hotkeys.key.numpad_5"},
		{KeyCode::Numpad6, "Numpad6", "ui.system_menu.hotkeys.key.numpad_6"},
		{KeyCode::Numpad7, "Numpad7", "ui.system_menu.hotkeys.key.numpad_7"},
		{KeyCode::Numpad8, "Numpad8", "ui.system_menu.hotkeys.key.numpad_8"},
		{KeyCode::Numpad9, "Numpad9", "ui.system_menu.hotkeys.key.numpad_9"},
		{KeyCode::NumpadMultiply, "NumpadMultiply", "ui.system_menu.hotkeys.key.numpad_multiply"},
		{KeyCode::NumpadAdd, "NumpadAdd", "ui.system_menu.hotkeys.key.numpad_add"},
		{KeyCode::NumpadSeparator, "NumpadSeparator", "ui.system_menu.hotkeys.key.numpad_separator"},
		{KeyCode::NumpadSubtract, "NumpadSubtract", "ui.system_menu.hotkeys.key.numpad_subtract"},
		{KeyCode::NumpadDecimal, "NumpadDecimal", "ui.system_menu.hotkeys.key.numpad_decimal"},
		{KeyCode::NumpadDivide, "NumpadDivide", "ui.system_menu.hotkeys.key.numpad_divide"},
		{KeyCode::NumLock, "NumLock", "ui.system_menu.hotkeys.key.num_lock"},
		{KeyCode::ScrollLock, "ScrollLock", "ui.system_menu.hotkeys.key.scroll_lock"},
		{KeyCode::Grave, "Grave", "ui.system_menu.hotkeys.key.grave"},
		{KeyCode::Hyphen, "Hyphen", "ui.system_menu.hotkeys.key.hyphen"},
		{KeyCode::Equal, "Equal", "ui.system_menu.hotkeys.key.equal"},
	};

	/// <summary>The key's name entry, or nullptr for a key that cannot be bound.</summary>
	static const key_name_entry* find_key(KeyCode key)
	{
		const auto it = std::ranges::find(key_names, key, &key_name_entry::key);
		return it != std::end(key_names) ? &*it : nullptr;
	}

	std::string_view key_name(KeyCode key)
	{
		const key_name_entry* entry = find_key(key);
		return entry ? entry->name : std::string_view{};
	}

	KeyCode key_from_name(std::string_view name)
	{
		const auto it = std::ranges::find(key_names, name, &key_name_entry::name);
		return it != std::end(key_names) ? it->key : KeyCode::Unknown;
	}

	std::string combo_text(const key_combo& combo)
	{
		const key_name_entry* entry = find_key(combo.key);
		if (!entry)
			return {};
		std::string text;
		const auto add_modifier = [&text](bool held, std::string_view label_key)
		{
			if (!held)
				return;
			text += tr(label_key);
			text += '+';
		};
		add_modifier(combo.ctrl, "ui.system_menu.hotkeys.modifier.ctrl");
		add_modifier(combo.shift, "ui.system_menu.hotkeys.modifier.shift");
		add_modifier(combo.alt, "ui.system_menu.hotkeys.modifier.alt");
		text += entry->label_key.empty() ? std::string(entry->name) : tr(entry->label_key);
		return text;
	}

	bool combo_types_text(const key_combo& combo)
	{
		if (combo.ctrl || combo.alt)
			return false;
		const int code = static_cast<int>(combo.key);
		const bool letter = code >= static_cast<int>(KeyCode::A) && code <= static_cast<int>(KeyCode::Z);
		const bool digit = code >= static_cast<int>(KeyCode::Num0) && code <= static_cast<int>(KeyCode::Num9);
		const bool numpad = code >= static_cast<int>(KeyCode::Numpad0) && code <= static_cast<int>(KeyCode::NumpadDivide)
			&& combo.key != KeyCode::NumpadSeparator;
		return letter || digit || numpad || combo.key == KeyCode::Space || combo.key == KeyCode::Grave
			|| combo.key == KeyCode::Hyphen || combo.key == KeyCode::Equal;
	}

	hotkey_bindings& hotkey_bindings::get()
	{
		static hotkey_bindings instance;
		return instance;
	}

	bool hotkey_bindings::all_default() const
	{
		for (int i = 0; i < hotkey_action::count; i++)
		{
			if (!is_default(static_cast<hotkey_action::type>(i)))
				return false;
		}
		return true;
	}

	/// <summary>Reads the saved entries over the defaults. An unknown action or key name, a refused combo, or a combo a
	/// second action also holds falls back to the default.</summary>
	/// <tags>hotkey, settings, validation</tags>
	void hotkey_bindings::load()
	{
		std::array<bool, hotkey_action::count> overridden{};
		for (int i = 0; i < hotkey_action::count; i++)
			m_combos[i] = hotkey_table[i].default_combo;

		for (const auto& [id, saved] : config_manager::get().get_hotkeys())
		{
			const auto row = std::ranges::find(hotkey_table, std::string_view(id), &hotkey_info::id);
			if (row == hotkey_table.end())
				continue;
			const auto action = static_cast<hotkey_action::type>(row - hotkey_table.begin());
			const bool unbound = saved.key == config_manager::unbound_hotkey_name;
			const key_combo combo = unbound ? key_combo{} : key_combo{key_from_name(saved.key), saved.ctrl, saved.shift, saved.alt};
			if (!unbound && combo.empty())
				continue;
			if (check_assignable(action, combo) != hotkey_refusal::none)
				continue;
			m_combos[action] = combo;
			overridden[action] = true;
		}

		// Two actions on one combo, or one on another's Ctrl or Shift variant: the overridden one goes back to its
		// default, until none is left (each pass drops one override)
		for (bool changed = true; changed;)
		{
			changed = false;
			for (int a = 0; a < hotkey_action::count && !changed; a++)
			{
				const auto action = static_cast<hotkey_action::type>(a);
				std::optional<hotkey_action::type> clash = owner_of(m_combos[a], action);
				if (!clash)
					clash = variant_owner_of(action, m_combos[a]);
				if (!clash)
					continue;
				const int back = overridden[a] ? a : *clash;
				if (!overridden[back])
					continue;
				m_combos[back] = hotkey_table[back].default_combo;
				overridden[back] = false;
				changed = true;
			}
		}
	}

	void hotkey_bindings::save() const
	{
		std::map<std::string, config_manager::hotkey_setting> saved;
		for (int i = 0; i < hotkey_action::count; i++)
		{
			const auto action = static_cast<hotkey_action::type>(i);
			if (is_default(action))
				continue;
			const key_combo& combo = m_combos[i];
			config_manager::hotkey_setting entry;
			entry.key = combo.empty() ? std::string(config_manager::unbound_hotkey_name) : std::string(key_name(combo.key));
			entry.ctrl = combo.ctrl;
			entry.shift = combo.shift;
			entry.alt = combo.alt;
			saved.emplace(std::string(hotkey_table[i].id), std::move(entry));
		}
		config_manager::get().set_hotkeys(std::move(saved));
	}

	hotkey_refusal::type hotkey_bindings::check_assignable(hotkey_action::type action, const key_combo& combo) const
	{
		if (combo.empty())
			return hotkey_refusal::none;
		switch (combo.key)
		{
		case KeyCode::Enter:
		case KeyCode::Escape:
		case KeyCode::Backspace:
		case KeyCode::Left:
		case KeyCode::Up:
		case KeyCode::Right:
		case KeyCode::Down:
		case KeyCode::LWin:
		case KeyCode::RWin:
			return hotkey_refusal::fixed;
		default:
			break;
		}
		if (key_name(combo.key).empty())
			return hotkey_refusal::unsupported;
		const hotkey_info& info = hotkey_table[action];
		if (combo.alt && combo.key == KeyCode::F4)
			return hotkey_refusal::reserved;
		const bool text_edit_key = combo.key == KeyCode::C || combo.key == KeyCode::V || combo.key == KeyCode::X || combo.key == KeyCode::A;
		if (combo.ctrl && !combo.shift && !combo.alt && text_edit_key && !(combo == info.default_combo))
			return hotkey_refusal::reserved;
		if (info.ctrl_assigns && combo.ctrl)
			return hotkey_refusal::ctrl_assigns;
		if (action == hotkey_action::screenshot && combo_types_text(combo))
			return hotkey_refusal::types_text;
		return hotkey_refusal::none;
	}

	std::optional<hotkey_action::type> hotkey_bindings::owner_of(const key_combo& combo, hotkey_action::type except) const
	{
		if (combo.empty())
			return std::nullopt;
		for (int i = 0; i < hotkey_action::count; i++)
		{
			if (i != except && m_combos[i] == combo)
				return static_cast<hotkey_action::type>(i);
		}
		return std::nullopt;
	}

	/// <summary>The combo with the modifier an action's handler reads added (Ctrl for F2/F3, Shift for Tab), or empty when it reads none.</summary>
	static key_combo variant_of(const hotkey_info& info, const key_combo& combo)
	{
		if (combo.empty() || (!info.ctrl_assigns && !info.shift_variant))
			return {};
		key_combo variant = combo;
		if (info.ctrl_assigns)
			variant.ctrl = true;
		if (info.shift_variant)
			variant.shift = true;
		return variant == combo ? key_combo{} : variant;
	}

	std::optional<hotkey_action::type> hotkey_bindings::variant_owner_of(hotkey_action::type action, const key_combo& combo) const
	{
		if (combo.empty())
			return std::nullopt;
		const key_combo own_variant = variant_of(hotkey_table[action], combo);
		for (int i = 0; i < hotkey_action::count; i++)
		{
			if (i == action || m_combos[i].empty())
				continue;
			const key_combo their_variant = variant_of(hotkey_table[i], m_combos[i]);
			if ((!their_variant.empty() && their_variant == combo) || (!own_variant.empty() && own_variant == m_combos[i]))
				return static_cast<hotkey_action::type>(i);
		}
		return std::nullopt;
	}

	void hotkey_bindings::assign(hotkey_action::type action, const key_combo& combo)
	{
		m_combos[action] = combo;
		save();
	}

	void hotkey_bindings::swap(hotkey_action::type action, hotkey_action::type other, const key_combo& combo)
	{
		const key_combo old = m_combos[action];
		m_combos[action] = combo;
		m_combos[other] = {};
		const bool fits = check_assignable(other, old) == hotkey_refusal::none && !owner_of(old, other)
			&& !variant_owner_of(other, old);
		m_combos[other] = fits ? old : key_combo{};
		save();
	}

	void hotkey_bindings::reset(hotkey_action::type action)
	{
		const key_combo& wanted = hotkey_table[action].default_combo;
		const auto holder = owner_of(wanted, action);
		m_combos[action] = wanted;
		// Another action rebound onto this default gives it up: back to its own default (the other half of a swap
		// gets it, as this action has just left it), or unbound when that is taken
		if (holder)
		{
			const key_combo& theirs = hotkey_table[*holder].default_combo;
			m_combos[*holder] = {};
			if (!owner_of(theirs, *holder) && !variant_owner_of(*holder, theirs))
				m_combos[*holder] = theirs;
		}
		// An action whose Ctrl or Shift variant overlaps the default is unbound
		if (const auto taken = variant_owner_of(action, wanted))
			m_combos[*taken] = {};
		save();
	}

	void hotkey_bindings::reset_all()
	{
		for (int i = 0; i < hotkey_action::count; i++)
			m_combos[i] = hotkey_table[i].default_combo;
		save();
	}

	hotkey_capture& hotkey_capture::get()
	{
		static hotkey_capture instance;
		return instance;
	}

	void hotkey_capture::begin(done_handler on_done)
	{
		m_on_done = std::move(on_done);
		m_active = true;
	}

	void hotkey_capture::cancel()
	{
		m_active = false;
		m_on_done = nullptr;
	}

	bool hotkey_capture::route_key_event(KeyCode key, bool pressed)
	{
		// Every key is swallowed until update() sees the taken key up with no edge left this iteration
		if (m_held != KeyCode::Unknown)
			return true;
		if (!m_active)
			return false;
		if (pressed && key != KeyCode::Unknown)
		{
			// Swallowed until it is up: its character, its release (where the Ctrl actions fire) and its polled state
			m_held = key;
			GameModeManager::set_input_swallowed(true);
			finish(key);
		}
		else if (!pressed && key == KeyCode::PrintScreen)
		{
			finish(key);   // some platforms send Print Screen's release only
		}
		return true;
	}

	void hotkey_capture::finish(KeyCode key)
	{
		const key_combo combo{key, hb::shared::input::is_ctrl_down(), hb::shared::input::is_shift_down(), hb::shared::input::is_alt_down()};
		m_active = false;
		done_handler on_done = std::move(m_on_done);
		m_on_done = nullptr;
		if (!on_done)
			return;
		const bool bare_key = combo.modifier_count() == 0;
		if (bare_key && key == KeyCode::Escape)
			on_done(hotkey_capture_result::cancelled, {});
		else if (bare_key && key == KeyCode::Backspace)
			on_done(hotkey_capture_result::cleared, {});
		else
			on_done(hotkey_capture_result::captured, combo);
	}

	void hotkey_capture::update(bool alt_enter_latched)
	{
		if (m_held == KeyCode::Unknown)
			return;
		// A press and release in one message pump leave the pressed edge for this iteration's screens: keep it hidden
		const IInput* input = hb::shared::input::get();
		const bool held = input && (input->is_key_down(m_held) || input->is_key_pressed(m_held) || input->is_key_released(m_held));
		if (!held)
			m_held = KeyCode::Unknown;
		GameModeManager::set_input_swallowed(held || alt_enter_latched);
	}
}
