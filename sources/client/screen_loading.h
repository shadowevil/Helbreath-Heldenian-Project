// screen_loading.h: Loading Screen Interface
// Resource loading screen that loads the game's assets while it animates.

#pragma once

#include "audio_manager.h"
#include "game_screen.h"
#include "object_shadows.h"
#include "screen_compositor.h"
#include "texture.h"
#include "world_art.h"
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace hb::client
{
class loading_worker;
}

/// <summary>The loading screen: loads every asset the game needs, then moves on to the main menu.</summary>
/// <tags>loading screen, worker thread, progress bar, asset loading</tags>
/// <remarks>The load is a fixed table of steps (HH-0620). A step's CPU half (config parsing, shadow masks, sound decoding)
/// runs on a loading_worker started with the screen; its main-thread half (sprites, textures, installing the results) runs in
/// on_update, as many steps as fit a few milliseconds per frame, so the screen keeps drawing. A step whose worker half has not
/// finished waits for it. A failure ends the client with an error, once (HH-0167); quitting mid-load stops the worker first
/// (stop_loading).</remarks>
class Screen_Loading : public IGameScreen
{
public:
	SCREEN_TYPE(Screen_Loading)

	GameMode get_game_mode() const override { return GameMode::Loading; }

	explicit Screen_Loading(CGame* game);
	~Screen_Loading() override;

	void on_initialize() override;
	void on_uninitialize() override;
	void on_update() override;
	void on_render() override;

	/// <summary>The share of the load done, 0-100.</summary>
	int get_progress() const;

	/// <summary>Stops the loading worker and waits for it. CGame::on_uninitialize calls it before it tears down what the
	/// worker reads; the screen's own teardown calls it too.</summary>
	void stop_loading();

private:
	using clock = std::chrono::steady_clock;

	/// <summary>One step of the load: its worker half (nullptr for a step wholly on the main thread) and its main half, which
	/// returns true once done and false to be called again next frame.</summary>
	struct load_step
	{
		std::string_view name;
		int weight;
		void (Screen_Loading::*prepare)(const std::stop_token&);
		bool (Screen_Loading::*apply)(clock::time_point deadline);
	};

	enum class load_state : std::uint8_t
	{
		loading,
		done,
		failed,
		/// <summary>stop_loading ran mid-load (the client is quitting): nothing more runs.</summary>
		stopped,
	};

	/// <summary>The steps, in order.</summary>
	static std::span<const load_step> steps();

	/// <summary>Logs the failure once, naming the step, shows the message and ends the client; no step runs after it.</summary>
	void fail(std::string_view step, const std::string& message, std::string_view detail);
	/// <summary>Logs the load's timing and moves on to the main menu.</summary>
	void finish();

	// Worker halves: they write only their own result member below
	void prepare_world(const std::stop_token& stop);
	void prepare_entities(const std::stop_token& stop);
	void prepare_shadows(const std::stop_token& stop);
	void prepare_sounds(const std::stop_token& stop);

	// Main halves
	bool apply_interface(clock::time_point deadline);
	bool apply_pixel_fonts(clock::time_point deadline);
	bool apply_world(clock::time_point deadline);
	bool apply_items(clock::time_point deadline);
	bool apply_male_bodies(clock::time_point deadline);
	bool apply_female_bodies(clock::time_point deadline);
	template <int first_type, int last_type>
	bool apply_npcs(clock::time_point deadline);
	template <bool female>
	bool apply_cosmetics(clock::time_point deadline);
	bool apply_equipment(clock::time_point deadline);
	bool apply_shadows(clock::time_point deadline);
	bool apply_sounds(clock::time_point deadline);
	bool apply_effects(clock::time_point deadline);

	load_state m_state = load_state::loading;
	std::size_t m_step = 0;
	int m_applied_weight = 0;
	/// <summary>How far the current step is (0-1), set by the steps that take several frames, so the bar moves during them.</summary>
	float m_step_fraction = 0.0f;
	int m_equip_load_cursor = 0;
	std::size_t m_font_cursor = 0;

	// Worker results, each read on the main thread only once the worker has finished that step
	bool m_world_parsed = false;
	hb::client::world_tables m_world;
	hb::client::object_shadow_plan m_shadows;
	std::uint32_t m_sample_rate = 0;
	decoded_sound_batch m_sounds;

	// Timing for the log line at the end: load start, the previous update, each frame's time, each frame's main-thread
	// apply time and each step's main-thread ms
	clock::time_point m_load_start{};
	clock::time_point m_last_update{};
	std::vector<double> m_frame_ms;
	std::vector<double> m_apply_ms;
	std::vector<double> m_step_ms;

	// screens.json "loading_screen" (the user's loading_screen_no_text.png): 16:9 backdrop fitted to the
	// window's height (centre 4:3 crop in letterbox)
	hb::client::composed_screen m_screen;
	// "Loading Data ..." baked once from Liberation Serif at art resolution, in the art's white and gold;
	// the gold copy over the white one is the progress bar
	std::unique_ptr<hb::shared::render::ITexture> m_label_white;
	std::unique_ptr<hb::shared::render::ITexture> m_label_gold;

	/// <summary>Last, so it is stopped and joined before the results it writes go.</summary>
	std::unique_ptr<hb::client::loading_worker> m_worker;
};
