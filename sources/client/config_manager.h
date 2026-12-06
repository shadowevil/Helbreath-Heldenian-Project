#pragma once

#include "display_settings.h"
#include "game/localization_language.h"
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

class CGame;

static const int MAX_SHORTCUTS = 5;
static const int MAX_MAGIC_SLOT = 100;
static const int MAX_SHORTCUT_SLOT = 200;

/// <summary>Holds the player's persisted client settings (shortcuts, audio, display, interface options) and reads
/// and writes them as settings.json. Setters mark the settings dirty and most save at once.</summary>
/// <tags>settings, settings.json, persistence</tags>
class config_manager
{
public:
	static config_manager& get();

	void initialize();
	void shutdown();

	bool load(const char* filename = "settings.json");
	bool save(const char* filename = "settings.json");

	/// <summary>False when the file existed but could not be parsed: the values are partial, so start-up must
	/// not save (the first later save backs the original up to &lt;file&gt;.bak).</summary>
	/// <tags>settings, load failure, settings.json</tags>
	bool is_loaded() const { return !m_load_failed; }

	/// <summary>The saved language choice to send at the next login.</summary>
	hb::shared::localization_language get_language() const { return m_language; }
	void set_language(hb::shared::localization_language language);

	/// <summary>The magic shortcut slot: -1 none, 0-99 a spell slot.</summary>
	/// <tags>shortcut, magic, hotkey</tags>
	short get_magic_shortcut() const { return m_magic_shortcut; }
	void set_magic_shortcut(short slot);

	/// <summary>An item or skill shortcut (index 0-4): -1 none, 0-199 a slot; -1 for an index out of range.</summary>
	/// <tags>shortcut, item, skill, hotkey</tags>
	short get_shortcut(int index) const;
	void set_shortcut(int index, short slot);

	/// <summary>The most recently used shortcut slot; kept at runtime only and never saved.</summary>
	short get_recent_shortcut() const { return m_recent_shortcut; }
	void set_recent_shortcut(short slot) { m_recent_shortcut = slot; }

	/// <summary>Audio volumes (0-100) and on/off switches for master, sound, music, ambient and UI.</summary>
	/// <tags>audio, volume, mute</tags>
	int get_master_volume() const { return m_master_volume; }
	int get_sound_volume() const { return m_sound_volume; }
	int get_music_volume() const { return m_music_volume; }
	int get_ambient_volume() const { return m_ambient_volume; }
	int get_ui_volume() const { return m_ui_volume; }
	bool is_master_enabled() const { return m_master_enabled; }
	bool is_sound_enabled() const { return m_sound_enabled; }
	bool is_music_enabled() const { return m_music_enabled; }
	bool is_ambient_enabled() const { return m_ambient_enabled; }
	bool is_ui_enabled() const { return m_ui_enabled; }

	void set_master_volume(int volume);
	void set_sound_volume(int volume);
	void set_music_volume(int volume);
	void set_ambient_volume(int volume);
	void set_ui_volume(int volume);
	void set_master_enabled(bool enabled);
	void set_sound_enabled(bool enabled);
	void set_music_enabled(bool enabled);
	void set_ambient_enabled(bool enabled);
	void set_ui_enabled(bool enabled);

	/// <summary>The display model (window mode, resolution, refresh rate, vsync, aspect, windowed
	/// decoration). The window applies it (IWindow::apply_display_settings); this only persists it.</summary>
	/// <tags>display, window mode, resolution, vsync, aspect</tags>
	const hb::shared::render::display_settings& get_display_settings() const { return m_display; }
	void set_display_settings(const hb::shared::render::display_settings& settings);
	/// <summary>The last fullscreen mode used (borderless when none): where Alt+Enter goes from windowed.</summary>
	/// <tags>fullscreen, window mode, alt+enter</tags>
	hb::shared::render::window_mode::type get_last_fullscreen_mode() const { return m_last_fullscreen_mode; }

	bool is_show_fps_enabled() const { return m_show_fps; }
	bool is_show_latency_enabled() const { return m_show_latency; }
	int get_detail_level() const { return m_detail_level; }
	bool is_dialog_transparency_enabled() const { return m_dialog_trans; }
	/// <summary>Whether the pixel faces are hinted (Font Hinting, default on; HH-0621).</summary>
	bool is_font_hinting_enabled() const { return m_font_hinting; }
	bool is_running_mode_enabled() const { return m_running_mode; }

	void set_show_fps_enabled(bool enabled);
	void set_show_latency_enabled(bool enabled);
	void set_detail_level(int level);
	void set_dialog_transparency_enabled(bool enabled);
	/// <summary>Flips dialog transparency (F11 and Ctrl+W).</summary>
	/// <tags>transparency setting, hotkey</tags>
	void toggle_dialog_transparency() { set_dialog_transparency_enabled(!m_dialog_trans); }
	void set_font_hinting_enabled(bool enabled);
	void set_running_mode_enabled(bool enabled);

	bool is_mouse_capture_enabled() const { return m_capture_mouse; }
	void set_mouse_capture_enabled(bool enabled);

	/// <summary>The tile grid overlay: simple dark lines over the map.</summary>
	/// <tags>tile grid, overlay, debug</tags>
	bool is_tile_grid_enabled() const { return m_tile_grid; }
	void set_tile_grid_enabled(bool enabled);

	/// <summary>The patching grid overlay: a debug grid coloured by zone.</summary>
	/// <tags>patching grid, overlay, debug</tags>
	bool is_patching_grid_enabled() const { return m_patching_grid; }
	void set_patching_grid_enabled(bool enabled);

	/// <summary>Reduces rendering while the window has lost focus.</summary>
	/// <tags>fps, throttle, background, focus</tags>
	bool is_background_fps_throttle_enabled() const { return m_background_fps_throttle; }
	void set_background_fps_throttle_enabled(bool enabled);

	/// <summary>Anti-aliasing strengths in percent, each one of render::aa_strength_steps (HH-0206); the
	/// renderer applies them (IRenderer::set_anti_aliasing), this only persists them.</summary>
	/// <tags>anti-aliasing, world, ui, rendering</tags>
	const hb::shared::render::anti_aliasing& get_anti_aliasing() const { return m_anti_aliasing; }
	void set_anti_aliasing(const hb::shared::render::anti_aliasing& strengths);

	/// <summary>Reduced motion: turns off camera shake effects.</summary>
	/// <tags>accessibility, camera shake, reduced motion</tags>
	bool is_reduced_motion_enabled() const { return m_reduced_motion; }
	void set_reduced_motion_enabled(bool enabled);

	/// <summary>Toggle to Chat: when on (the default), Enter is required to start chat; when off, any printable key
	/// activates chat.</summary>
	/// <tags>chat, input, keyboard</tags>
	bool is_toggle_to_chat_enabled() const { return m_toggle_to_chat; }
	void set_toggle_to_chat_enabled(bool enabled);

	/// <summary>The minimap zoom tier: 0 whole-map overview, then progressively closer tiers.</summary>
	/// <tags>minimap, zoom</tags>
	int get_minimap_zoom_level() const { return m_minimap_zoom_level; }
	void set_minimap_zoom_level(int level);

	/// <summary>One saved hotkey: a key by its stored name (hb::client::key_name, or unbound_hotkey_name) and its modifiers.</summary>
	/// <tags>hotkeys, settings.json</tags>
	struct hotkey_setting
	{
		std::string key;
		bool ctrl = false;
		bool shift = false;
		bool alt = false;
	};
	static constexpr std::string_view unbound_hotkey_name = "none";

	/// <summary>The saved hotkeys by action id: only those that differ from the default (HH-0681). hotkey_bindings
	/// validates them and writes the whole set back on a change.</summary>
	/// <tags>hotkeys, rebinding, settings.json</tags>
	const std::map<std::string, hotkey_setting>& get_hotkeys() const { return m_hotkeys; }
	void set_hotkeys(std::map<std::string, hotkey_setting> hotkeys);

	/// <summary>Quick Actions are always on: pickup during movement, 95% action unlock and responsive stops.</summary>
	/// <tags>quick actions, movement, pickup</tags>
	bool is_quick_actions_enabled() const { return true; }

	/// <summary>True while there are unsaved changes.</summary>
	bool is_dirty() const { return m_dirty; }
	void mark_clean() { m_dirty = false; }

private:
	config_manager() = default;
	~config_manager() = default;
	config_manager(const config_manager&) = delete;
	config_manager& operator=(const config_manager&) = delete;

	void set_defaults();
	int clamp(int value, int min, int max);

	hb::shared::localization_language m_language = hb::shared::localization_language::english;

	short m_magic_shortcut;
	short m_shortcuts[MAX_SHORTCUTS];
	short m_recent_shortcut;

	int m_master_volume;
	int m_sound_volume;
	int m_music_volume;
	int m_ambient_volume;
	int m_ui_volume;
	bool m_master_enabled;
	bool m_sound_enabled;
	bool m_music_enabled;
	bool m_ambient_enabled;
	bool m_ui_enabled;

	hb::shared::render::display_settings m_display;
	hb::shared::render::window_mode::type m_last_fullscreen_mode = hb::shared::render::window_mode::borderless_fullscreen;

	bool m_show_fps;
	bool m_show_latency;
	int m_detail_level;
	bool m_dialog_trans;
	bool m_font_hinting;
	bool m_running_mode;
	bool m_capture_mouse;
	bool m_background_fps_throttle;
	bool m_tile_grid;
	bool m_patching_grid;
	bool m_reduced_motion;
	hb::shared::render::anti_aliasing m_anti_aliasing;
	bool m_toggle_to_chat;
	int m_minimap_zoom_level;
	std::map<std::string, hotkey_setting> m_hotkeys;

	bool m_dirty;
	bool m_initialized;
	bool m_load_failed = false;      // the file existed but did not parse
	bool m_backup_pending = false;   // copy it to <file>.bak before the first save overwrites it
};

namespace hb::client
{
	/// <summary>Loads settings.json and applies its shortcuts and audio settings to the game.</summary>
	/// <tags>settings, shortcuts, audio, startup</tags>
	void read_settings(CGame* game);

	/// <summary>Takes the game's shortcuts and audio settings into the settings and saves settings.json.</summary>
	/// <tags>settings, shortcuts, audio, save</tags>
	void write_settings(CGame* game);
}
