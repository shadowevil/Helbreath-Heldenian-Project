#include "hotkey_manager.h"
#include "common_types.h"
#include "input.h"
#include "text_input_manager.h"
#include <utility>

namespace hotkey_action = hb::client::hotkey_action;
namespace hotkey_trigger = hb::client::hotkey_trigger;
using hb::client::hotkey_info_of;

constexpr uint32_t auto_repeat_cooldown_ms = 500;

HotkeyManager& HotkeyManager::get()
{
	static HotkeyManager s_instance;
	return s_instance;
}

void HotkeyManager::clear()
{
	m_entries.clear();
}

void HotkeyManager::register_hotkey(hotkey_action::type action, std::function<void()> callback)
{
	const hb::client::key_combo& combo = hb::client::hotkey_bindings::get().combo(action);
	if (combo.empty())
		return;
	m_entries.push_back(Entry{ action, combo, std::move(callback) });
}

/// <remarks>Matching is hb::client::combo_matches; the match with the most modifiers wins, so Ctrl+F5 bound elsewhere is not also F5.</remarks>
const HotkeyManager::Entry* HotkeyManager::action_for(KeyCode vk) const
{
	const bool ctrl = hb::shared::input::is_ctrl_down();
	const bool shift = hb::shared::input::is_shift_down();
	const bool alt = hb::shared::input::is_alt_down();

	const Entry* best = nullptr;
	for (const auto& entry : m_entries)
	{
		const hb::client::key_combo& c = entry.combo;
		const bool matches = hb::client::combo_matches(c, hotkey_info_of(entry.action).trigger, vk, ctrl, shift, alt);
		if (matches && (!best || c.modifier_count() > best->combo.modifier_count()))
			best = &entry;
	}
	return best;
}

bool HotkeyManager::blocked_by_typing()
{
	return text_input_manager::get().is_active();
}

bool HotkeyManager::handle_key_down(KeyCode vk)
{
	const Entry* entry = action_for(vk);
	if (!entry)
		return false;
	const hb::client::hotkey_info& info = hotkey_info_of(entry->action);
	// A key-up binding owns this press: nothing happens until the release. While typing the key is the text field's
	if (info.trigger != hotkey_trigger::key_down || blocked_by_typing())
		return true;
	if (info.auto_repeat)
	{
		const uint32_t now = GameClock::get_time_ms();
		if (now - m_last_repeat_ms < auto_repeat_cooldown_ms)
			return true;
		m_last_repeat_ms = now;
	}
	else if (!hb::shared::input::is_key_pressed(vk))
	{
		return true;   // a held key's auto-repeat: only the first press acts
	}
	if (entry->callback)
		entry->callback();
	return true;
}

bool HotkeyManager::handle_key_up(KeyCode vk)
{
	const Entry* entry = action_for(vk);
	if (!entry || hotkey_info_of(entry->action).trigger != hotkey_trigger::key_up)
		return false;
	if (!blocked_by_typing() && entry->callback)
		entry->callback();
	return true;
}
