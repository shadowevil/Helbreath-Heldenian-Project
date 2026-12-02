#include "audio_manager.h"
#include "asset_library.h"
#include "json.hpp"
#include "load_timing.h"
#include "log.h"
#include "resolution_config.h"
#include "game.h"
#include "screen_on_game.h"
#include "weather_manager.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <stdexcept>
#include <span>
#include <string>
#include <string_view>
#include <vector>

audio_manager& audio_manager::get()
{
	static audio_manager instance;
	return instance;
}

bool audio_manager::initialize()
{

	if (m_initialized)
		return m_sound_available;

	ma_engine_config engineConfig = ma_engine_config_init();

	ma_result result = ma_engine_init(&engineConfig, &m_engine);
	if (result != MA_SUCCESS)
	{
		m_sound_available = false;
		m_initialized = true;
		return false;
	}

	result = ma_sound_group_init(&m_engine, 0, NULL, &m_sfx_group);
	if (result == MA_SUCCESS)
	{
		m_sfx_group_initialized = true;
		ma_sound_group_set_volume(&m_sfx_group, volume_to_float(m_sound_volume));
	}

	result = ma_sound_group_init(&m_engine, 0, NULL, &m_ambient_group);
	if (result == MA_SUCCESS)
	{
		m_ambient_group_initialized = true;
		ma_sound_group_set_volume(&m_ambient_group, volume_to_float(m_ambient_volume));
	}

	result = ma_sound_group_init(&m_engine, 0, NULL, &m_ui_group);
	if (result == MA_SUCCESS)
	{
		m_ui_group_initialized = true;
		ma_sound_group_set_volume(&m_ui_group, volume_to_float(m_ui_volume));
	}

	ma_engine_set_volume(&m_engine, volume_to_float(m_master_volume));

	m_sound_available = true;
	m_initialized = true;
	return true;
}

bool audio_manager::decode_memory(std::span<const std::uint8_t> bytes, std::uint32_t sample_rate, decoded_sound& out)
{
	// Decode to f32 at the engine's sample rate so playback doesn't need resampling
	ma_decoder_config decoderConfig = ma_decoder_config_init(ma_format_f32, 0, sample_rate);
	ma_decoder decoder;

	ma_result result = ma_decoder_init_memory(bytes.data(), bytes.size(), &decoderConfig, &decoder);
	if (result != MA_SUCCESS)
		return false;

	ma_uint64 totalFrames = 0;
	result = ma_decoder_get_length_in_pcm_frames(&decoder, &totalFrames);
	if (result != MA_SUCCESS || totalFrames == 0)
	{
		ma_decoder_uninit(&decoder);
		return false;
	}

	ma_uint32 bytesPerFrame = ma_get_bytes_per_frame(decoder.outputFormat, decoder.outputChannels);
	size_t dataSize = (size_t)(totalFrames * bytesPerFrame);

	void* data = std::malloc(dataSize);
	if (data == nullptr)
	{
		ma_decoder_uninit(&decoder);
		return false;
	}

	ma_uint64 framesRead = 0;
	result = ma_decoder_read_pcm_frames(&decoder, data, totalFrames, &framesRead);

	out.data = data;
	out.frameCount = framesRead;
	out.format = decoder.outputFormat;
	out.channels = decoder.outputChannels;
	out.sampleRate = decoder.outputSampleRate;
	out.loaded = true;

	ma_decoder_uninit(&decoder);
	return true;
}

void audio_manager::free_decoded_sound(decoded_sound& sound)
{
	if (sound.data != nullptr)
	{
		std::free(sound.data);
		sound.data = nullptr;
	}
	sound.frameCount = 0;
	sound.loaded = false;
}

decoded_sound_batch audio_manager::decode_sound_table(std::uint32_t sample_rate, const std::stop_token& stop)
{
	constexpr std::string_view table_path = "general/config/sounds.json";
	const auto& assets = hb::client::asset_library::get();

	nlohmann::json table;
	try
	{
		table = nlohmann::json::parse(assets.read_text(table_path));
	}
	catch (const nlohmann::json::exception& e)
	{
		throw std::runtime_error(std::format("malformed {}: {}", table_path, e.what()));
	}

	struct sound_kind
	{
		std::string_view name;
		sound_type type;
		int count;
	};
	constexpr std::array<sound_kind, 3> kinds{{
		{ "character", sound_type::character, AUDIO_MAX_CHARACTER_SOUNDS },
		{ "monster", sound_type::monster, AUDIO_MAX_MONSTER_SOUNDS },
		{ "effect", sound_type::effect, AUDIO_MAX_EFFECT_SOUNDS },
	}};

	if (!table.is_object())
		throw std::runtime_error(std::format("malformed {}: not an object", table_path));
	decoded_sound_batch batch;
	hb::client::load_stopwatch read_time;
	hb::client::load_stopwatch decode_time;
	for (const auto& [kind_name, entries] : table.items())
	{
		const auto kind = std::ranges::find(kinds, kind_name, &sound_kind::name);
		if (kind == kinds.end())
			throw std::runtime_error(std::format("{}: unknown kind '{}'", table_path, kind_name));
		if (!entries.is_object())
			throw std::runtime_error(std::format("malformed {}: '{}' is not an object", table_path, kind_name));

		for (const auto& [id_text, name] : entries.items())
		{
			if (stop.stop_requested())
				return batch;
			int id = 0;
			const auto parsed = std::from_chars(id_text.data(), id_text.data() + id_text.size(), id);
			if (parsed.ec != std::errc() || parsed.ptr != id_text.data() + id_text.size() || id < 1 || id >= kind->count)
				throw std::runtime_error(std::format("{}: {} id '{}' is outside 1-{}", table_path, kind_name, id_text, kind->count - 1));
			if (!name.is_string())
				throw std::runtime_error(std::format("malformed {}: {} {} is not a name", table_path, kind_name, id_text));

			const std::string entry = "general/sounds/" + name.get<std::string>() + ".wav";
			read_time.start();
			const std::vector<std::uint8_t> bytes = assets.read(entry);
			read_time.stop();
			decode_time.start();
			decoded_sound_batch::entry decoded{ kind->type, id, {}, nullptr };
			if (!decode_memory(bytes, sample_rate, decoded.sound))
				throw std::runtime_error(std::format("sound not decoded: {}", entry));
			decoded.data.reset(decoded.sound.data);
			decoded.sound.data = nullptr;
			decode_time.stop();
			batch.entries.push_back(std::move(decoded));
		}
	}
	batch.read_ms = read_time.ms();
	batch.decode_ms = decode_time.ms();
	return batch;
}

void audio_manager::adopt_sounds(decoded_sound_batch&& batch)
{
	for (decoded_sound_batch::entry& held : batch.entries)
	{
		decoded_sound* slot = sound_slot(held.type, held.index);
		if (slot == nullptr)
			continue;
		free_decoded_sound(*slot);
		*slot = held.sound;
		slot->data = held.data.release();
	}
	hb::logger::log("Sounds: {} decoded (read {:.0f} ms, decode {:.0f} ms)", batch.entries.size(), batch.read_ms, batch.decode_ms);
	batch.entries.clear();
}

std::uint32_t audio_manager::sample_rate()
{
	return m_sound_available ? ma_engine_get_sample_rate(&m_engine) : 0;
}

void audio_manager::shutdown()
{
	if (!m_initialized)
		return;

	stop_music();

	unload_sounds();

	if (m_sfx_group_initialized)
	{
		ma_sound_group_uninit(&m_sfx_group);
		m_sfx_group_initialized = false;
	}
	if (m_ambient_group_initialized)
	{
		ma_sound_group_uninit(&m_ambient_group);
		m_ambient_group_initialized = false;
	}
	if (m_ui_group_initialized)
	{
		ma_sound_group_uninit(&m_ui_group);
		m_ui_group_initialized = false;
	}

	if (m_sound_available)
	{
		ma_engine_uninit(&m_engine);
	}

	m_initialized = false;
	m_sound_available = false;
}

void audio_manager::unload_sounds()
{
	for (auto& active : m_active_sounds)
	{
		if (active.inUse)
		{
			if (active.soundInitialized)
			{
				ma_sound_stop(&active.sound);
				ma_sound_uninit(&active.sound);
				active.soundInitialized = false;
			}
			active.inUse = false;
		}
	}

	for (int i = 0; i < AUDIO_MAX_CHARACTER_SOUNDS; i++)
		free_decoded_sound(m_character_sounds[i]);

	for (int i = 0; i < AUDIO_MAX_MONSTER_SOUNDS; i++)
		free_decoded_sound(m_monster_sounds[i]);

	for (int i = 0; i < AUDIO_MAX_EFFECT_SOUNDS; i++)
		free_decoded_sound(m_effect_sounds[i]);

	stop_music();
}

void audio_manager::cleanup_finished_sounds()
{
	for (auto& active : m_active_sounds)
	{
		if (active.inUse && active.soundInitialized && !ma_sound_is_playing(&active.sound))
		{
			ma_sound_uninit(&active.sound);
			active.soundInitialized = false;
			active.inUse = false;
		}
	}
}

float audio_manager::volume_to_float(int volume) const
{
	if (volume <= 0) return 0.0f;
	if (volume >= 100) return 1.0f;
	return volume / 100.0f;
}

decoded_sound* audio_manager::sound_slot(sound_type type, int index)
{
	switch (type)
	{
	case sound_type::character:
		if (index >= 0 && index < AUDIO_MAX_CHARACTER_SOUNDS)
			return &m_character_sounds[index];
		break;
	case sound_type::monster:
		if (index >= 0 && index < AUDIO_MAX_MONSTER_SOUNDS)
			return &m_monster_sounds[index];
		break;
	case sound_type::effect:
		if (index >= 0 && index < AUDIO_MAX_EFFECT_SOUNDS)
			return &m_effect_sounds[index];
		break;
	}
	return nullptr;
}

decoded_sound* audio_manager::get_decoded_sound(sound_type type, int index)
{
	decoded_sound* slot = sound_slot(type, index);
	return slot != nullptr && slot->loaded ? slot : nullptr;
}

ma_sound_group* audio_manager::get_group_for_sound(sound_type type, int index)
{
	if (type == sound_type::effect)
	{
		// Ambient: E38 (rain loop)
		if (index == 38)
			return &m_ambient_group;

		// UI: E14 (click), E23 (notification), E24 (transaction), E25 (war notification), E29 (item place), E53 (error)
		if (index == 14 || index == 23 || index == 24 || index == 25 || index == 29 || index == 53)
			return &m_ui_group;
	}

	return &m_sfx_group;
}

bool audio_manager::is_category_enabled(sound_type type, int index) const
{
	if (type == sound_type::effect)
	{
		if (index == 38)
			return m_ambient_enabled;

		if (index == 14 || index == 23 || index == 24 || index == 25 || index == 29 || index == 53)
			return m_ui_enabled;
	}

	return m_sound_enabled;
}

void audio_manager::play_game_sound(sound_type type, int index, int distance, int pan)
{
	if (!m_sound_available || !is_category_enabled(type, index))
		return;

	cleanup_finished_sounds();

	decoded_sound* decoded = get_decoded_sound(type, index);
	if (decoded == nullptr)
		return;

	float volume = 1.0f;

	// The audible range follows the resolution: view centre-to-edge in tiles (view_center_tile_x/y) plus a few beyond the screen edge
	if (distance > 0)
	{
		const auto& res = hb::shared::render::ResolutionConfig::get();
		int maxDist = std::max(res.view_center_tile_x(), res.view_center_tile_y()) + 4;
		if (maxDist < 10) maxDist = 10;
		if (distance >= maxDist)
			return;
		volume *= (1.0f - (static_cast<float>(distance) / maxDist));
	}

	if (volume < 0.01f)
		return;

	int instanceCount = 0;
	active_sound* oldest = nullptr;
	for (auto& active : m_active_sounds)
	{
		if (active.inUse && active.soundInitialized && active.type == type && active.index == index
			&& ma_sound_is_playing(&active.sound))
		{
			instanceCount++;
			if (oldest == nullptr || active.startOrder < oldest->startOrder)
				oldest = &active;
		}
	}
	if (instanceCount >= MAX_INSTANCES_PER_SOUND && oldest != nullptr)
	{
		ma_sound_stop(&oldest->sound);
		ma_sound_uninit(&oldest->sound);
		oldest->soundInitialized = false;
		oldest->inUse = false;
	}

	active_sound* slot = nullptr;
	for (auto& active : m_active_sounds)
	{
		if (!active.inUse)
		{
			slot = &active;
			break;
		}
	}

	if (slot == nullptr)
	{
		for (auto& active : m_active_sounds)
		{
			if (active.soundInitialized && !ma_sound_is_playing(&active.sound))
			{
				ma_sound_uninit(&active.sound);
				active.soundInitialized = false;
				active.inUse = false;
				slot = &active;
				break;
			}
		}
	}

	if (slot == nullptr)
		return;

	ma_result result = ma_audio_buffer_ref_init(decoded->format, decoded->channels, decoded->data, decoded->frameCount, &slot->bufferRef);
	if (result != MA_SUCCESS)
		return;

	ma_sound_group* group = get_group_for_sound(type, index);
	result = ma_sound_init_from_data_source(&m_engine, &slot->bufferRef, MA_SOUND_FLAG_NO_SPATIALIZATION, group, &slot->sound);
	if (result != MA_SUCCESS)
		return;

	slot->inUse = true;
	slot->soundInitialized = true;
	slot->type = type;
	slot->index = index;
	slot->startOrder = ++m_sound_order;

	ma_sound_set_volume(&slot->sound, volume);

	// pan -100..100 maps to -1.0..1.0
	if (pan != 0)
	{
		float panValue = pan / 100.0f;
		if (panValue < -1.0f) panValue = -1.0f;
		if (panValue > 1.0f) panValue = 1.0f;
		ma_sound_set_pan(&slot->sound, panValue);
	}

	ma_sound_start(&slot->sound);
}

void audio_manager::play_sound_loop(sound_type type, int index)
{
	if (!m_sound_available || !is_category_enabled(type, index))
		return;

	decoded_sound* decoded = get_decoded_sound(type, index);
	if (decoded == nullptr)
		return;

	cleanup_finished_sounds();

	active_sound* slot = nullptr;
	for (auto& active : m_active_sounds)
	{
		if (!active.inUse)
		{
			slot = &active;
			break;
		}
	}

	if (slot == nullptr)
		return;

	ma_result result = ma_audio_buffer_ref_init(decoded->format, decoded->channels, decoded->data, decoded->frameCount, &slot->bufferRef);
	if (result != MA_SUCCESS)
		return;

	ma_sound_group* group = get_group_for_sound(type, index);
	result = ma_sound_init_from_data_source(&m_engine, &slot->bufferRef, MA_SOUND_FLAG_NO_SPATIALIZATION, group, &slot->sound);
	if (result != MA_SUCCESS)
		return;

	slot->inUse = true;
	slot->soundInitialized = true;
	ma_sound_set_looping(&slot->sound, MA_TRUE);
	ma_sound_start(&slot->sound);
}

void audio_manager::stop_sound(sound_type type, int index)
{
	for (auto& active : m_active_sounds)
	{
		if (active.inUse && active.soundInitialized && active.type == type && active.index == index)
		{
			ma_sound_stop(&active.sound);
			ma_sound_uninit(&active.sound);
			active.soundInitialized = false;
			active.inUse = false;
		}
	}
}

void audio_manager::stop_all_sounds()
{
	for (auto& active : m_active_sounds)
	{
		if (active.inUse)
		{
			if (active.soundInitialized)
			{
				ma_sound_stop(&active.sound);
				ma_sound_uninit(&active.sound);
				active.soundInitialized = false;
			}
			active.inUse = false;
		}
	}
}

void audio_manager::play_music(const char* trackName)
{
	if (!m_sound_available)
		return;

	if (trackName == nullptr || trackName[0] == '\0')
		return;

	if (m_bgm_loaded && m_current_music_track == trackName)
		return;

	stop_music();

	if (!m_music_enabled)
		return;

	const std::string entry = std::string("general/music/") + trackName + ".wav";
	try
	{
		m_bgm_bytes = std::make_shared<const std::vector<uint8_t>>(hb::client::asset_library::get().read(entry));
	}
	catch (const std::exception& e)
	{
		hb::logger::error("music not read: {}", e.what());
		return;
	}

	if (ma_decoder_init_memory(m_bgm_bytes->data(), m_bgm_bytes->size(), nullptr, &m_bgm_decoder) != MA_SUCCESS)
	{
		hb::logger::error("music not decoded: {}", entry);
		m_bgm_bytes.reset();
		return;
	}

	if (ma_sound_init_from_data_source(&m_engine, &m_bgm_decoder, 0, nullptr, &m_bgm_sound) != MA_SUCCESS)
	{
		ma_decoder_uninit(&m_bgm_decoder);
		m_bgm_bytes.reset();
		return;
	}

	m_bgm_loaded = true;
	m_current_music_track = trackName;

	ma_sound_set_volume(&m_bgm_sound, volume_to_float(m_music_volume));
	ma_sound_set_looping(&m_bgm_sound, MA_TRUE);

	ma_sound_start(&m_bgm_sound);
}

void audio_manager::stop_music()
{
	if (m_bgm_loaded)
	{
		ma_sound_stop(&m_bgm_sound);
		ma_sound_uninit(&m_bgm_sound);
		ma_decoder_uninit(&m_bgm_decoder);
		m_bgm_bytes.reset();
		m_bgm_loaded = false;
	}
	m_current_music_track.clear();
}

bool audio_manager::is_music_playing() const
{
	if (!m_bgm_loaded)
		return false;

	return ma_sound_is_playing(&m_bgm_sound) == MA_TRUE;
}

void audio_manager::set_master_volume(int volume)
{
	if (volume < 0) volume = 0;
	if (volume > 100) volume = 100;
	m_master_volume = volume;

	if (m_initialized && m_sound_available)
	{
		ma_engine_set_volume(&m_engine, m_master_enabled ? volume_to_float(volume) : 0.0f);
	}
}

void audio_manager::set_master_enabled(bool enabled)
{
	m_master_enabled = enabled;

	if (m_initialized && m_sound_available)
	{
		ma_engine_set_volume(&m_engine, enabled ? volume_to_float(m_master_volume) : 0.0f);
	}
}

void audio_manager::set_sound_volume(int volume)
{
	if (volume < 0) volume = 0;
	if (volume > 100) volume = 100;
	m_sound_volume = volume;

	if (m_sfx_group_initialized)
	{
		ma_sound_group_set_volume(&m_sfx_group, volume_to_float(volume));
	}
}

void audio_manager::set_music_volume(int volume)
{
	if (volume < 0) volume = 0;
	if (volume > 100) volume = 100;
	m_music_volume = volume;

	if (m_bgm_loaded)
	{
		ma_sound_set_volume(&m_bgm_sound, volume_to_float(volume));
	}
}

void audio_manager::set_sound_enabled(bool enabled)
{
	m_sound_enabled = enabled;

	if (!enabled)
	{
		stop_all_sounds();
	}
}

void audio_manager::set_music_enabled(bool enabled)
{
	bool wasEnabled = m_music_enabled;
	m_music_enabled = enabled;

	if (wasEnabled && !enabled)
	{
		stop_music();
	}
}

void audio_manager::set_ambient_volume(int volume)
{
	if (volume < 0) volume = 0;
	if (volume > 100) volume = 100;
	m_ambient_volume = volume;

	if (m_ambient_group_initialized)
	{
		ma_sound_group_set_volume(&m_ambient_group, volume_to_float(volume));
	}
}

void audio_manager::set_ui_volume(int volume)
{
	if (volume < 0) volume = 0;
	if (volume > 100) volume = 100;
	m_ui_volume = volume;

	if (m_ui_group_initialized)
	{
		ma_sound_group_set_volume(&m_ui_group, volume_to_float(volume));
	}
}

void audio_manager::set_ambient_enabled(bool enabled)
{
	m_ambient_enabled = enabled;

	if (!enabled)
	{
		if (m_ambient_group_initialized)
		{
			ma_sound_group_set_volume(&m_ambient_group, 0.0f);
		}
	}
	else
	{
		if (m_ambient_group_initialized)
		{
			ma_sound_group_set_volume(&m_ambient_group, volume_to_float(m_ambient_volume));
		}
	}
}

void audio_manager::set_ui_enabled(bool enabled)
{
	m_ui_enabled = enabled;

	if (!enabled)
	{
		if (m_ui_group_initialized)
		{
			ma_sound_group_set_volume(&m_ui_group, 0.0f);
		}
	}
	else
	{
		if (m_ui_group_initialized)
		{
			ma_sound_group_set_volume(&m_ui_group, volume_to_float(m_ui_volume));
		}
	}
}

void audio_manager::set_listener_position(int worldX, int worldY)
{
	m_listener_x = worldX;
	m_listener_y = worldY;
}

void audio_manager::update()
{
	cleanup_finished_sounds();
}

namespace hb::client
{
	/// <summary>Plays the background music for the current location; the Christmas carol while it snows at Christmas.</summary>
	/// <tags>music, bgm, location, christmas</tags>
	void start_bgm(CGame* game)
	{
		const char* trackName = "maintm";

		if ((game->on_game()->m_is_xmas == true) && (weather_manager::get().is_snowing()))
		{
			trackName = "carol";
		}
		else if (game->m_cur_location.starts_with("aresden"))
		{
			trackName = "aresden";
		}
		else if (game->m_cur_location.starts_with("elvine"))
		{
			trackName = "elvine";
		}
		else if (game->m_cur_location.starts_with("dglv"))
		{
			trackName = "dungeon";
		}
		else if (game->m_cur_location.starts_with("middled1"))
		{
			trackName = "dungeon";
		}
		else if (game->m_cur_location.starts_with("middleland"))
		{
			trackName = "middleland";
		}
		else if (game->m_cur_location.starts_with("druncncity"))
		{
			trackName = "druncncity";
		}
		else if (game->m_cur_location.starts_with("inferniaA"))
		{
			trackName = "middleland";
		}
		else if (game->m_cur_location.starts_with("inferniaB"))
		{
			trackName = "middleland";
		}
		else if (game->m_cur_location.starts_with("maze"))
		{
			trackName = "dungeon";
		}
		else if (game->m_cur_location.starts_with("abaddon"))
		{
			trackName = "abaddon";
		}

		audio_manager::get().play_music(trackName);
	}
}
