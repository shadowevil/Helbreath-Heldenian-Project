#pragma once

#include "miniaudio.h"
#include <string>
#include <cstdint>
#include <cstdlib>
#include <vector>
#include <array>
#include <memory>
#include <span>
#include <stop_token>

// Maximum sound effects per category
static const int AUDIO_MAX_CHARACTER_SOUNDS = 25;   // C1-C24
static const int AUDIO_MAX_MONSTER_SOUNDS = 160;    // M1-M156
static const int AUDIO_MAX_EFFECT_SOUNDS = 55;      // E1-E53

// Maximum concurrent playing sounds (active sound pool)
static const int AUDIO_MAX_ACTIVE_SOUNDS = 32;

// Sound types matching existing categories
enum class sound_type
{
	character,  // Combat sounds (C1-C24)
	monster,    // Magic/Monster sounds (M1-M156)
	effect      // Environmental/effect sounds (E1-E53)
};

// Decoded sound data stored in our own memory (bypasses miniaudio resource manager)
struct decoded_sound
{
	void* data = nullptr;
	ma_uint64 frameCount = 0;
	ma_format format = ma_format_f32;
	ma_uint32 channels = 0;
	ma_uint32 sampleRate = 0;
	bool loaded = false;
};

/// <summary>The sound table decoded off the main thread (HH-0620), waiting for audio_manager::adopt_sounds; frees whatever it
/// still holds when it goes.</summary>
/// <tags>sound effects, loading worker, wav decode</tags>
struct decoded_sound_batch
{
	/// <summary>Frees a decoded buffer (decode_memory allocates it with std::malloc).</summary>
	struct free_deleter
	{
		void operator()(void* data) const noexcept { std::free(data); }
	};

	/// <summary>One decoded sound: its slot, its format (sound.data stays null) and the buffer, owned until adopted.</summary>
	struct entry
	{
		sound_type type = sound_type::character;
		int index = 0;
		decoded_sound sound;
		std::unique_ptr<void, free_deleter> data;
	};

	std::vector<entry> entries;
	/// <summary>Time spent reading and decoding, for the load's log line.</summary>
	double read_ms = 0.0;
	double decode_ms = 0.0;
};

class audio_manager
{
public:
	static audio_manager& get();

	/// <summary>Starts the miniaudio engine, creates the effects, ambient and UI sound groups (each with its own volume) and applies the master volume. Returns false, leaving sound unavailable, when the engine fails to start.</summary>
	/// <tags>sound group</tags>
	bool initialize();
	void shutdown();

	/// <summary>Reads general/config/sounds.json and decodes every character, monster and effect sound it lists, at sample_rate
	/// (the engine's, read on the main thread). Touches no audio_manager state: safe on the loading worker. Throws
	/// std::runtime_error naming the problem when the table is missing or malformed or a sound does not decode; a stop request
	/// returns what is decoded so far.</summary>
	/// <tags>sound effects, loading worker</tags>
	static decoded_sound_batch decode_sound_table(std::uint32_t sample_rate, const std::stop_token& stop);

	/// <summary>Takes the batch's sounds into their slots, freeing what a slot held. Main thread.</summary>
	/// <tags>sound effects</tags>
	void adopt_sounds(decoded_sound_batch&& batch);

	/// <summary>The engine's sample rate, which sounds are decoded at; 0 while sound is unavailable.</summary>
	std::uint32_t sample_rate();

	void unload_sounds();
	void cleanup_finished_sounds();

	/// <summary>Plays a sound once. A positive distance fades it out over the view range and drops it beyond; pan runs -100 to 100. At most MAX_INSTANCES_PER_SOUND copies of one sound play together: the oldest is stopped first. Dropped silently when no pool slot is free.</summary>
	/// <tags>positional sound, distance attenuation</tags>
	void play_game_sound(sound_type type, int index, int distance = 0, int pan = 0);
	/// <summary>Plays a sound on a loop until stop_sound or stop_all_sounds; dropped when no pool slot is free.</summary>
	/// <tags>ambient loop</tags>
	void play_sound_loop(sound_type type, int index);
	void stop_sound(sound_type type, int index);
	void stop_all_sounds();

	/// <summary>Plays general/music/&lt;trackName&gt;.wav from the asset archive on a loop, replacing the current track; does nothing for the track already playing or while music is disabled.</summary>
	/// <tags>music</tags>
	void play_music(const char* trackName);
	void stop_music();
	bool is_music_playing() const;
	const std::string& get_current_music_track() const { return m_current_music_track; }

	// Volume control (0-100 scale)
	void set_master_volume(int volume);
	void set_sound_volume(int volume);
	void set_music_volume(int volume);
	void set_ambient_volume(int volume);
	void set_ui_volume(int volume);
	int get_master_volume() const { return m_master_volume; }
	int get_sound_volume() const { return m_sound_volume; }
	int get_music_volume() const { return m_music_volume; }
	int get_ambient_volume() const { return m_ambient_volume; }
	int get_ui_volume() const { return m_ui_volume; }

	void set_master_enabled(bool enabled);
	void set_sound_enabled(bool enabled);
	void set_music_enabled(bool enabled);
	/// <summary>Mutes the ambient group when disabled and restores its volume when enabled.</summary>
	/// <tags>ambient</tags>
	void set_ambient_enabled(bool enabled);
	void set_ui_enabled(bool enabled);
	bool is_master_enabled() const { return m_master_enabled; }
	bool is_sound_enabled() const { return m_sound_enabled; }
	bool is_music_enabled() const { return m_music_enabled; }
	bool is_ambient_enabled() const { return m_ambient_enabled; }
	bool is_ui_enabled() const { return m_ui_enabled; }

	bool is_sound_available() const { return m_sound_available; }

	void set_listener_position(int worldX, int worldY);
	int get_listener_x() const { return m_listener_x; }
	int get_listener_y() const { return m_listener_y; }

	/// <summary>Releases finished sounds; called once per frame.</summary>
	void update();

private:
	audio_manager() = default;
	~audio_manager() = default;
	audio_manager(const audio_manager&) = delete;
	audio_manager& operator=(const audio_manager&) = delete;

	/// <summary>Decodes WAV bytes held in memory to 32-bit float at sample_rate (the engine's, so playback needs no resampling) into a decoded_sound buffer, bypassing miniaudio's resource manager. Uses no engine state.</summary>
	/// <tags>wav decode</tags>
	static bool decode_memory(std::span<const std::uint8_t> bytes, std::uint32_t sample_rate, decoded_sound& out);
	static void free_decoded_sound(decoded_sound& sound);

	/// <summary>Converts a 0-100 volume to 0.0-1.0.</summary>
	float volume_to_float(int volume) const;

	/// <summary>Returns the decoded sound for a type and index, or nullptr when the index is out of range or not loaded.</summary>
	decoded_sound* get_decoded_sound(sound_type type, int index);

	/// <summary>Returns the slot for a type and index, loaded or not, or nullptr when the index is out of range.</summary>
	decoded_sound* sound_slot(sound_type type, int index);

	/// <summary>Returns the ambient group for the rain loop, the UI group for the UI effect sounds, and the effects group for everything else.</summary>
	/// <tags>sound group, ui sounds, ambient</tags>
	ma_sound_group* get_group_for_sound(sound_type type, int index);

	/// <summary>Returns the enable flag of the group get_group_for_sound routes this sound to.</summary>
	bool is_category_enabled(sound_type type, int index) const;

	ma_engine m_engine;
	bool m_sound_available = false;
	bool m_initialized = false;

	// Sound effect groups (for separate volume control per category)
	ma_sound_group m_sfx_group;
	bool m_sfx_group_initialized = false;

	ma_sound_group m_ambient_group;
	bool m_ambient_group_initialized = false;

	ma_sound_group m_ui_group;
	bool m_ui_group_initialized = false;

	// Pre-decoded sound data (our own memory, no resource manager)
	std::array<decoded_sound, AUDIO_MAX_CHARACTER_SOUNDS> m_character_sounds = {};
	std::array<decoded_sound, AUDIO_MAX_MONSTER_SOUNDS> m_monster_sounds = {};
	std::array<decoded_sound, AUDIO_MAX_EFFECT_SOUNDS> m_effect_sounds = {};

	// Active sound pool for concurrent playback
	static const int MAX_INSTANCES_PER_SOUND = 2;

	struct active_sound {
		ma_audio_buffer_ref bufferRef;
		ma_sound sound;
		sound_type type = sound_type::character;
		int index = 0;
		uint32_t startOrder = 0;
		bool inUse = false;
		bool soundInitialized = false;
	};
	std::array<active_sound, AUDIO_MAX_ACTIVE_SOUNDS> m_active_sounds;
	uint32_t m_sound_order = 0;

	// Background music: the track's bytes, the decoder reading them, and the sound playing the decoder (released in that order)
	std::shared_ptr<const std::vector<uint8_t>> m_bgm_bytes;
	ma_decoder m_bgm_decoder;
	ma_sound m_bgm_sound;
	bool m_bgm_loaded = false;

	std::string m_current_music_track;

	// Volume (0-100)
	int m_master_volume = 100;
	int m_sound_volume = 100;
	int m_music_volume = 100;
	int m_ambient_volume = 100;
	int m_ui_volume = 100;

	bool m_master_enabled = true;
	bool m_sound_enabled = true;
	bool m_music_enabled = true;
	bool m_ambient_enabled = true;
	bool m_ui_enabled = true;

	int m_listener_x = 0;
	int m_listener_y = 0;
};

class CGame;

namespace hb::client
{
	/// <summary>Plays the background music for the current location.</summary>
	/// <tags>music, bgm, location</tags>
	void start_bgm(CGame* game);
}
