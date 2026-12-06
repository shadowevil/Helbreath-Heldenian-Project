#pragma once

#include "hotkey_bindings.h"
#include "input.h"  // For KeyCode
#include <cstdint>
#include <functional>
#include <vector>

/// <summary>The in-game hotkey dispatcher: each action registers its handler, and its key and trigger come from the
/// binding table (hotkey_bindings). After a rebind the screen clears it and registers again. Nothing fires while a
/// text input is active (d-178).</summary>
/// <tags>hotkey, dispatch, key binding</tags>
class HotkeyManager
{
public:
	static HotkeyManager& get();

	void clear();
	/// <summary>Registers an action's handler under the action's current binding (an unbound action never fires).</summary>
	void register_hotkey(hb::client::hotkey_action::type action, std::function<void()> callback);
	/// <summary>Fires the action bound to a press, if any; true when a binding owns the key (handled or held back).</summary>
	bool handle_key_down(KeyCode vk);
	/// <summary>Fires the key-up action bound to a release, if any.</summary>
	bool handle_key_up(KeyCode vk);

private:
	HotkeyManager() = default;
	~HotkeyManager() = default;
	HotkeyManager(const HotkeyManager&) = delete;
	HotkeyManager& operator=(const HotkeyManager&) = delete;

	struct Entry
	{
		hb::client::hotkey_action::type action;
		hb::client::key_combo combo;
		std::function<void()> callback;
	};

	/// <summary>The entry a key with the held modifiers resolves to: one action per key event, the most specific match.</summary>
	const Entry* action_for(KeyCode vk) const;
	/// <summary>True while a text input is active: then no action fires and its key is the text field's (d-178).</summary>
	static bool blocked_by_typing();

	std::vector<Entry> m_entries;
	uint32_t m_last_repeat_ms = 0;   // the auto-repeat actions' (potions') shared 500 ms cooldown
};
