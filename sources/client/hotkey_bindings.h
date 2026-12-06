#pragma once

#include "claude_testing.h"
#include "input.h"
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

// The game's rebindable hotkeys (HH-0681): one table of actions with their default key and trigger, the
// player's bindings over it (settings.json "hotkeys", only what differs from the default), and the key capture the
// System Menu's Hotkeys page uses. HotkeyManager registers every action from this table. The fixed keys (Enter to
// chat, Alt+Enter, Alt+F4, Esc, the arrows, the text-field keys) are not in the table and cannot be bound.
namespace hb::client
{
	namespace hotkey_action
	{
		enum type : int
		{
			help,
			help_alt,
			character,
			inventory,
			magic,
			skills,
			chat_history,
			system_menu,
			system_menu_alt,
			system_menu_alt2,
			guide_map,
			shortcut_f2,
			shortcut_f3,
			cast_magic,
			magic_circle_1,
			magic_circle_2,
			magic_circle_3,
			magic_circle_4,
			magic_circle_5,
			magic_circle_6,
			magic_circle_7,
			magic_circle_8,
			magic_circle_9,
			magic_circle_10,
			special_ability,
			combat_mode,
			safe_attack,
			force_attack,
			health_potion,
			mana_potion,
			transparency,
			transparency_alt,
			detail_level,
			sound_toggle,
			running_mode,
			map_zoom_in,
			map_zoom_in_alt,
			map_zoom_out,
			map_zoom_out_alt,
			whisper_target,
			recall_chat,
			screenshot,
#ifdef DEF_CLAUDE_TESTING
			debug_menu,
#endif
			count
		};
	}

	namespace hotkey_group
	{
		enum type : uint8_t
		{
			windows,
			combat,
			interface_options,
			count
		};
	}

	namespace hotkey_trigger
	{
		enum type : uint8_t
		{
			key_down,   // fires on the press; a bare key also fires with modifiers held, as the old key switch did
			key_up      // fires on the release, with exactly its modifiers
		};
	}

	/// <summary>A key and the modifiers held with it; an empty combo (KeyCode::Unknown) is an unbound action.</summary>
	/// <tags>hotkey, key combo, modifiers</tags>
	struct key_combo
	{
		KeyCode key = KeyCode::Unknown;
		bool ctrl = false;
		bool shift = false;
		bool alt = false;

		bool empty() const { return key == KeyCode::Unknown; }
		int modifier_count() const { return (ctrl ? 1 : 0) + (shift ? 1 : 0) + (alt ? 1 : 0); }
		bool operator==(const key_combo&) const = default;
	};

	/// <summary>One action's row of the binding table.</summary>
	/// <tags>hotkey, binding table, defaults</tags>
	struct hotkey_info
	{
		std::string_view id;           // its name in settings.json
		std::string_view label_key;    // its localization key on the Hotkeys page
		hotkey_group::type group;
		key_combo default_combo;       // today's key, the 3.82 key since HH-0680
		hotkey_trigger::type trigger;
		bool auto_repeat;             // fires again while held, at most every 500 ms (the potions)
		bool ctrl_assigns;             // Ctrl with its key assigns the shortcut (F2, F3): its combo takes no Ctrl
		bool shift_variant;            // its handler reads Shift (Tab reverses the focus): Shift with its key is its own
	};

	/// <summary>True when a key event with these modifiers held fires a combo of this trigger. A bare combo fires whatever
	/// is held, as the old key switch and Print Screen did (Ctrl+F2 assigns, Shift+Tab reverses); a key-down combo needs at
	/// least its modifiers; a key-up combo with modifiers needs exactly them (Ctrl+Shift+D is not Ctrl+D).</summary>
	/// <tags>hotkey, key combo, modifiers, matching</tags>
	/// <remarks>HotkeyManager and the screenshot check in CGame both match with this, so a press and its release agree.</remarks>
	inline bool combo_matches(const key_combo& combo, hotkey_trigger::type trigger, KeyCode key, bool ctrl, bool shift, bool alt)
	{
		if (combo.empty() || combo.key != key)
			return false;
		if (combo.modifier_count() == 0 || trigger == hotkey_trigger::key_down)
			return (!combo.ctrl || ctrl) && (!combo.shift || shift) && (!combo.alt || alt);
		return combo.ctrl == ctrl && combo.shift == shift && combo.alt == alt;
	}

	/// <summary>Returns the table row of an action.</summary>
	/// <tags>hotkey, binding table</tags>
	const hotkey_info& hotkey_info_of(hotkey_action::type action);

	/// <summary>Returns the ASCII name a key is stored under in settings.json ("F5", "PageUp"), or "" for a key that cannot be bound.</summary>
	/// <tags>hotkey, key name, settings</tags>
	std::string_view key_name(KeyCode key);
	/// <summary>Returns the key a stored name stands for, or KeyCode::Unknown for an unknown name.</summary>
	/// <tags>hotkey, key name, settings</tags>
	KeyCode key_from_name(std::string_view name);
	/// <summary>Returns a combo as the player reads it ("Ctrl+F5"), modifiers and key names localized; "" for an empty combo.</summary>
	/// <tags>hotkey, key name, localization</tags>
	std::string combo_text(const key_combo& combo);
	/// <summary>True when the combo types a character (a printable key without Ctrl or Alt).</summary>
	/// <tags>hotkey, typing, chat</tags>
	bool combo_types_text(const key_combo& combo);

	namespace hotkey_refusal
	{
		enum type : uint8_t
		{
			none,
			reserved,       // Alt+F4, Ctrl+C/V/X/A (unless the action's own default)
			fixed,          // Enter, Esc, the arrows, Backspace, the Windows keys
			ctrl_assigns,   // a Ctrl combo for F2 or F3's shortcut
			types_text,     // the screenshot works on every screen, the login screens' text fields too: it needs Ctrl or Alt
			taken,          // another action reads this combo as its Ctrl or Shift variant
			unsupported     // a key with no stored name
		};
	}

	/// <summary>The player's bindings over the table: loaded from config_manager, saved back with only the entries that differ from the default.</summary>
	/// <tags>hotkey, bindings, settings.json</tags>
	/// <remarks>Callers re-register HotkeyManager (Screen_OnGame::register_hotkeys) after a change; nothing needs a restart.</remarks>
	class hotkey_bindings
	{
	public:
		/// <summary>The bindings, read from the loaded settings on first use.</summary>
		static hotkey_bindings& get();

		const key_combo& combo(hotkey_action::type action) const { return m_combos[action]; }
		bool is_default(hotkey_action::type action) const { return m_combos[action] == hotkey_info_of(action).default_combo; }
		bool all_default() const;

		/// <summary>Why a combo cannot be bound to an action (none when it can). An empty combo (cleared) always can.</summary>
		/// <tags>hotkey, reserved keys, refusal</tags>
		hotkey_refusal::type check_assignable(hotkey_action::type action, const key_combo& combo) const;
		/// <summary>The other action bound to exactly this combo, if any.</summary>
		std::optional<hotkey_action::type> owner_of(const key_combo& combo, hotkey_action::type except) const;
		/// <summary>The other action whose Ctrl or Shift variant overlaps the combo (either way round), if any.</summary>
		std::optional<hotkey_action::type> variant_owner_of(hotkey_action::type action, const key_combo& combo) const;

		/// <summary>Binds an action (an empty combo unbinds it) and saves.</summary>
		void assign(hotkey_action::type action, const key_combo& combo);
		/// <summary>Binds an action to the combo other holds; other takes the action's old combo when it may, else is unbound. Saves.</summary>
		void swap(hotkey_action::type action, hotkey_action::type other, const key_combo& combo);
		/// <summary>Puts one action, or every action, back on its default and saves (the saved entry goes).</summary>
		void reset(hotkey_action::type action);
		void reset_all();

	private:
		hotkey_bindings() { load(); }
		void load();
		void save() const;

		std::array<key_combo, hotkey_action::count> m_combos{};
	};

	namespace hotkey_capture_result
	{
		enum type : uint8_t
		{
			cancelled,   // Esc
			cleared,     // Backspace
			captured
		};
	}

	/// <summary>Takes the next key the player presses, with its modifiers, for the Hotkeys page. While it waits, and until
	/// the taken key is released, no key, character or polled key state reaches the game or chat.</summary>
	/// <tags>hotkey, key capture, input isolation</tags>
	/// <remarks>CGame::on_key_event routes every key here first; CGame::on_text_input drops characters while
	/// swallows_text(); the polled IInput state is hidden from the screens by GameModeManager::set_input_swallowed until
	/// the key is up.</remarks>
	class hotkey_capture
	{
	public:
		using done_handler = std::function<void(hotkey_capture_result::type, const key_combo&)>;

		static hotkey_capture& get();

		/// <summary>Starts waiting for a key; on_done runs once with the result. A capture already waiting is dropped.</summary>
		void begin(done_handler on_done);
		/// <summary>Stops waiting without calling the handler.</summary>
		void cancel();
		bool is_active() const { return m_active; }

		/// <summary>Called for every non-modifier key event before the game sees it; true when the capture took it.</summary>
		bool route_key_event(KeyCode key, bool pressed);
		/// <summary>True while typed characters belong to the capture.</summary>
		bool swallows_text() const { return m_active || m_held != KeyCode::Unknown; }
		/// <summary>Per update, after Alt+Enter's: holds the swallow while the taken key is down (another user of the shared
		/// flag may have cleared it) and ends it once the key is up, a lost release included.</summary>
		/// <param name="alt_enter_latched">Alt+Enter's own swallow is still held: the flag stays set when the capture lets go.</param>
		void update(bool alt_enter_latched);

	private:
		hotkey_capture() = default;
		void finish(KeyCode key);

		done_handler m_on_done;
		bool m_active = false;
		KeyCode m_held = KeyCode::Unknown;   // the taken key, swallowed until it is up
	};
}
