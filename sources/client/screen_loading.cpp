// screen_loading.cpp: Loading Screen Implementation
// Loads every sprite, tile, effect and sound through a fixed step table: the CPU half of a step on the loading worker, its
// main-thread half a few milliseconds per frame, so the progress bar keeps moving (HH-0620).

#include "screen_loading.h"
#include "front_end_backdrop.h"
#include "asset_library.h"
#include "game.h"
#include "game_mode_manager.h"
#include "game_fonts.h"
#include "global_def.h"
#include "weather_manager.h"
#include "item_sprite_metadata.h"
#include "sprite_load_entities.h"
#include "sprite_load_items.h"
#include "sprite_load_interface.h"
#include "effect_sprites.h"
#include "load_timing.h"
#include "localization.h"
#include "loading_worker.h"
#include "renderer_factory.h"
#include "log.h"
#include "text_renderer.h"
#include <algorithm>
#include <array>
#include <exception>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

constexpr int label_pad = 2;  // transparent texture pixels around the baked label's ink
/// <summary>Main-thread time per frame for the steps' main halves; a step that starts inside it may run past it.</summary>
constexpr std::chrono::milliseconds apply_budget{6};

Screen_Loading::Screen_Loading(CGame* game)
	: IGameScreen(game)
{
}

Screen_Loading::~Screen_Loading()
{
	stop_loading();
}

std::span<const Screen_Loading::load_step> Screen_Loading::steps()
{
	// Weights are the progress bar's share of each step. The worker runs the prepare halves in this order, ahead of the main
	// thread: the main-only sprite steps between them never wait for it
	static constexpr std::array<load_step, 18> table{{
		{"interface", 2, nullptr, &Screen_Loading::apply_interface},
		{"pixel fonts", 2, nullptr, &Screen_Loading::apply_pixel_fonts},
		{"world", 4, &Screen_Loading::prepare_world, &Screen_Loading::apply_world},
		{"items", 4, nullptr, &Screen_Loading::apply_items},
		{"male bodies", 4, &Screen_Loading::prepare_entities, &Screen_Loading::apply_male_bodies},
		{"female bodies", 4, nullptr, &Screen_Loading::apply_female_bodies},
		{"monsters 10-25", 4, nullptr, &Screen_Loading::apply_npcs<10, 25>},
		// Type 35, the energy sphere, is an ordinary entity (entities/crusade/energy_sphere)
		{"monsters 26-35", 4, nullptr, &Screen_Loading::apply_npcs<26, 35>},
		{"monsters 36-47", 4, nullptr, &Screen_Loading::apply_npcs<36, 47>},
		{"monsters 48-58", 4, nullptr, &Screen_Loading::apply_npcs<48, 58>},
		{"monsters 59-75", 4, nullptr, &Screen_Loading::apply_npcs<59, 75>},
		{"monsters 76-89", 4, nullptr, &Screen_Loading::apply_npcs<76, 89>},
		{"male cosmetics", 4, nullptr, &Screen_Loading::apply_cosmetics<false>},
		{"female cosmetics", 4, nullptr, &Screen_Loading::apply_cosmetics<true>},
		{"equipment", 44, nullptr, &Screen_Loading::apply_equipment},
		{"shadows", 4, &Screen_Loading::prepare_shadows, &Screen_Loading::apply_shadows},
		{"sounds", 2, &Screen_Loading::prepare_sounds, &Screen_Loading::apply_sounds},
		{"effects", 2, nullptr, &Screen_Loading::apply_effects},
	}};
	return table;
}

void Screen_Loading::on_initialize()
{
	// Load the loading screen art first so it can render immediately
	m_screen.load(*m_game->m_Renderer, "loading_screen");

	// The label in Liberation Serif (Times New Roman metrics), rasterised once in art pixels: size 35
	// matches the art's old baked label (229 px wide); white and gold are that label's two colours
	constexpr int label_pixel_size = 35;
	constexpr hb::shared::render::Color label_white{182, 177, 173};
	constexpr hb::shared::render::Color label_gold{246, 205, 10};
	if (hb::shared::text::ITextRenderer* text = hb::shared::text::GetTextRenderer())
	{
		const hb::shared::text::text_run run{text->load_face("general/fonts/liberation_serif_regular.ttf"), label_pixel_size};
		if (run.face > 0)
		{
			const auto& loading_label = hb::client::tr("ui.loading.label");
			m_label_white.reset(text->bake_run(loading_label, run, label_white, label_pad));
			m_label_gold.reset(text->bake_run(loading_label, run, label_gold, label_pad));
		}
	}
	if (!m_label_white || !m_label_gold)
		hb::logger::error("Loading screen label not rendered (general/fonts/liberation_serif_regular.ttf)");

	m_state = load_state::loading;
	m_step = 0;
	m_applied_weight = 0;
	m_step_fraction = 0.0f;
	m_equip_load_cursor = 0;
	m_font_cursor = 0;

	// What the worker needs from the main thread is read here, before it starts
	m_sample_rate = audio_manager::get().sample_rate();
	m_step_ms.assign(steps().size(), 0.0);
	std::vector<hb::client::loading_worker::job> jobs;
	for (const load_step& step : steps())
	{
		if (step.prepare == nullptr)
			jobs.emplace_back();
		else
			jobs.emplace_back([this, prepare = step.prepare](const std::stop_token& stop) { (this->*prepare)(stop); });
	}
	m_load_start = clock::now();
	try
	{
		m_worker = std::make_unique<hb::client::loading_worker>(std::move(jobs));
	}
	catch (const std::system_error& ex)
	{
		fail("worker start", hb::client::tr("ui.loading.error.worker_start", {{"detail", ex.what()}}));
	}
}

void Screen_Loading::on_uninitialize()
{
	stop_loading();
	m_screen.release();
	m_label_white.reset();
	m_label_gold.reset();
}

void Screen_Loading::stop_loading()
{
	if (m_state == load_state::loading)
		m_state = load_state::stopped;
	m_worker.reset();
}

int Screen_Loading::get_progress() const
{
	const std::span<const load_step> table = steps();
	int total = 0;
	for (const load_step& step : table)
		total += step.weight;
	if (m_state == load_state::done)
		return 100;
	const float current = m_step < table.size() ? static_cast<float>(table[m_step].weight) * m_step_fraction : 0.0f;
	return static_cast<int>((static_cast<float>(m_applied_weight) + current) * 100.0f / static_cast<float>(total));
}

void Screen_Loading::on_update()
{
	if (m_state != load_state::loading || !m_worker)
		return;

	// Frame time as the loading screen sees it: update to update, which spans the previous frame's steps, draw and present
	const clock::time_point update_start = clock::now();
	if (m_last_update != clock::time_point{})
		m_frame_ms.push_back(std::chrono::duration<double, std::milli>(update_start - m_last_update).count());
	m_last_update = update_start;

	if (const std::optional<std::string> error = m_worker->error())
	{
		// The worker stopped at the job that threw: the first one not completed
		const std::size_t failed_step = m_worker->completed();
		fail(failed_step < steps().size() ? steps()[failed_step].name : "worker",
			hb::client::tr("ui.loading.error.game_art", {{"detail", *error}}));
		return;
	}

	// Run main halves until the budget is spent. A step that throws (a config the archives lack or cannot parse, such as
	// general/config/effects.json) must end the client with an error: an exception escaping the frame loop reaches
	// std::terminate, which in a Debug build sits in a modal CRT dialog (HH-0167)
	const std::span<const load_step> table = steps();
	const clock::time_point deadline = update_start + apply_budget;
	try
	{
		while (m_step < table.size() && m_state == load_state::loading)
		{
			const load_step& step = table[m_step];
			if (step.prepare != nullptr && m_worker->completed() <= m_step)
				break;
			const clock::time_point step_start = clock::now();
			const bool done = (this->*step.apply)(deadline);
			m_step_ms[m_step] += hb::client::ms_since(step_start);
			if (!done || m_state != load_state::loading)
				break;
			m_applied_weight += step.weight;
			m_step_fraction = 0.0f;
			++m_step;
			if (clock::now() >= deadline)
				break;
		}
	}
	catch (const std::exception& ex)
	{
		fail(table[m_step].name, hb::client::tr("ui.loading.error.game_art", {{"detail", ex.what()}}));
		return;
	}
	m_apply_ms.push_back(hb::client::ms_since(update_start));

	if (m_step == table.size() && m_state == load_state::loading)
		finish();
}

void Screen_Loading::fail(std::string_view step, const std::string& message)
{
	hb::logger::error("Loading step {} failed: {}", step, message);
	m_state = load_state::failed;
	stop_loading();
	hb::shared::render::Window::show_error(hb::client::tr("ui.loading.error.title").c_str(), message.c_str());
	hb::client::change_game_mode(m_game, GameMode::Null);
}

void Screen_Loading::finish()
{
	m_state = load_state::done;
	const std::span<const load_step> table = steps();
	double worker_ms = 0.0;
	std::string step_times;
	for (std::size_t i = 0; i < table.size(); i++)
	{
		const double prepared = table[i].prepare != nullptr ? m_worker->job_ms(i) : 0.0;
		worker_ms += prepared;
		step_times += std::format(" {} {:.0f}/{:.0f};", table[i].name, m_step_ms[i], prepared);
	}
	const hb::client::frame_time_summary frames = hb::client::summarize_frame_times(m_frame_ms);
	const hb::client::frame_time_summary applies = hb::client::summarize_frame_times(m_apply_ms);
	constexpr double hitch_ms = 33.0;
	const auto hitches = std::ranges::count_if(m_frame_ms, [](double ms) { return ms > hitch_ms; });
	hb::logger::log("Loading: {:.0f} ms total, {} frames, frame max {:.1f} ms, p95 {:.1f} ms, {} over {:.0f} ms; main apply per "
		"frame max {:.1f} ms, p95 {:.1f} ms; worker {:.0f} ms", hb::client::ms_since(m_load_start), m_frame_ms.size(), frames.max_ms,
		frames.p95_ms, hitches, hitch_ms, applies.max_ms, applies.p95_ms, worker_ms);
	hb::logger::log("Loading steps (main ms / worker ms):{}", step_times);
	stop_loading();
	hb::client::change_game_mode(m_game, GameMode::MainMenu);
}

void Screen_Loading::on_render()
{
	// screens.json "loading_screen" (HH-0082, HH-0612): the user's 1920x1080 backdrop without text
	constexpr float backdrop_w = 1920.0f;
	constexpr float backdrop_h = 1080.0f;
	// Where the label's ink starts on the backdrop: the classic screen's place (626,552 in 800x600),
	// inside the centre 4:3 crop
	constexpr float label_dest_x = 1367.0f;
	constexpr float label_dest_y = 994.0f;

	hb::shared::render::IRenderer* renderer = m_game->m_Renderer;
	const hb::shared::render::art_fit fit = hb::shared::render::height_fit(renderer->get_screen_extent(), backdrop_w, backdrop_h);
	hb::client::draw_front_end_backdrop(*renderer, m_screen.picture(), fit);

	// Progress bar: the gold label over the white one, filled left to right with the progress (0-100); both
	// are art-pixel textures placed and scaled like the backdrop
	if (m_label_white && m_label_gold)
	{
		const float w = static_cast<float>(m_label_white->get_width());
		const float h = static_cast<float>(m_label_white->get_height());
		const float x = fit.x(label_dest_x - label_pad);
		const float y = fit.y(label_dest_y - label_pad);
		const float filled = w * static_cast<float>(get_progress()) / 100.0f;
		renderer->draw_texture_region(m_label_white.get(), 0.0f, 0.0f, w, h, x, y, w * fit.scale, h * fit.scale);
		renderer->draw_texture_region(m_label_gold.get(), 0.0f, 0.0f, filled, h, x, y, filled * fit.scale, h * fit.scale);
	}
	draw_version();
	draw_copyright();
}

void Screen_Loading::prepare_world(const std::stop_token&)
{
	m_world_parsed = hb::client::world_art::parse(m_world);
}

void Screen_Loading::prepare_entities(const std::stop_token&)
{
	hb::client::parse_entity_config();
}

void Screen_Loading::prepare_shadows(const std::stop_token& stop)
{
	// From the worker's own world tables: the main thread copies them into world_art, it never changes them
	m_shadows = hb::client::prepare_object_shadows(m_world, stop);
}

void Screen_Loading::prepare_sounds(const std::stop_token& stop)
{
	if (m_sample_rate != 0)
		m_sounds = audio_manager::decode_sound_table(m_sample_rate, stop);
}

bool Screen_Loading::apply_interface(clock::time_point)
{
	// The panel and HUD kits draw every dialog and the action bar (no sprite fallback): without them the
	// client cannot run, so a failed load (logged by load_ui_kits) ends it here
	clock::time_point started = clock::now();
	if (!m_game->load_ui_kits())
	{
		fail("interface", hb::client::tr("ui.loading.error.interface",
			{{"files", "general/config/panel_kit.json, user_interface.json"}}));
		return false;
	}
	const double kits_ms = hb::client::ms_since(started);

	started = clock::now();
	hb::client::load_interface_sprites(*m_game);
	hb::logger::log("Loading interface: kits {:.0f} ms, sprites {:.0f} ms", kits_ms, hb::client::ms_since(started));
	return true;
}

bool Screen_Loading::apply_pixel_fonts(clock::time_point)
{
	// The interface fonts (Bitmap1, Bitmap2), the numbers and the damage-number / status fonts (SprFont3_*): TTFs laid out
	// as the old sheets 000, 001 and 003 were. Each rasterises its glyphs through the text renderer's GPU glyph page, so it
	// stays on the main thread, one font per frame
	const std::span<const GameFont::pixel_font_spec> fonts = GameFont::pixel_fonts;
	const GameFont::pixel_font_spec& spec = fonts[m_font_cursor++];
	const clock::time_point started = clock::now();
	if (!hb::shared::text::load_pixel_font(spec.id, spec.path, spec.size, spec.baseline, GameFont::pixel_font_space))
		hb::logger::error("Cannot load pixel font {}", spec.path);
	hb::logger::log("Loading pixel font {}: {:.0f} ms", spec.path, hb::client::ms_since(started));
	m_step_fraction = static_cast<float>(m_font_cursor) / static_cast<float>(fonts.size());
	return m_font_cursor >= fonts.size();
}

bool Screen_Loading::apply_world(clock::time_point)
{
	// Ground tiles, rooms and objects from world.hba (tiles.json, rooms.json, objects.json); without them no map draws
	if (!m_world_parsed)
	{
		fail("world", hb::client::tr("ui.loading.error.world_art",
			{{"files", "general/config/tiles.json, rooms.json, objects.json"}}));
		return false;
	}
	hb::client::world_art::get().install(*m_game, m_world);
	return true;
}

bool Screen_Loading::apply_items(clock::time_point)
{
	hb::client::load_dynamic_object_sprites(*m_game);
	hb::client::load_item_atlas_sprites(*m_game);

	// Item sprite metadata (display_id -> frame index mappings)
	item_sprite_manager::get().load(hb::client::asset_library::get().read_text("general/config/item_sprite_metadata.json"));
	return true;
}

bool Screen_Loading::apply_male_bodies(clock::time_point)
{
	hb::client::load_doll_sprites(*m_game);
	hb::client::load_player_body_sprites(*m_game, false);
	return true;
}

bool Screen_Loading::apply_female_bodies(clock::time_point)
{
	hb::client::load_pet_sprites(*m_game);
	hb::client::load_player_body_sprites(*m_game, true);
	return true;
}

template <int first_type, int last_type>
bool Screen_Loading::apply_npcs(clock::time_point)
{
	hb::client::load_npc_sprites(*m_game, first_type, last_type);
	return true;
}

template <bool female>
bool Screen_Loading::apply_cosmetics(clock::time_point)
{
	// Gail and the gate (types 90-91) load with the male cosmetics, as they always have
	if (!female)
		hb::client::load_npc_sprites(*m_game, 90, 91);
	hb::client::load_player_cosmetic_sprites(*m_game, female);
	return true;
}

bool Screen_Loading::apply_equipment(clock::time_point deadline)
{
	// Per-item equipment sprites from the metadata, as many as the frame's budget allows (at least one)
	int index = 0;
	bool first = true;
	item_sprite_manager::get().for_each_equippable([&](const item_sprite_entry& entry) {
		const int current = index++;
		if (current < m_equip_load_cursor || (!first && clock::now() >= deadline))
			return;
		first = false;
		hb::client::load_item_model_sprites(*m_game, entry);
		m_equip_load_cursor = current + 1;
	});
	m_step_fraction = index > 0 ? static_cast<float>(m_equip_load_cursor) / static_cast<float>(index) : 1.0f;
	if (m_equip_load_cursor < index)
		return false;
	hb::logger::log("Equipment sprites: loaded {} equippable items into m_equip_sprites", index);
	return true;
}

bool Screen_Loading::apply_shadows(clock::time_point deadline)
{
	// A missing or malformed object_shadows.json was logged by the worker; the objects then draw without shadows
	const bool done = hb::client::install_object_shadows(*m_game->m_Renderer, m_shadows, deadline);
	if (!m_shadows.images.empty())
		m_step_fraction = static_cast<float>(m_shadows.installed) / static_cast<float>(m_shadows.images.size());
	return done;
}

bool Screen_Loading::apply_sounds(clock::time_point)
{
	if (m_sample_rate != 0)
		audio_manager::get().adopt_sounds(std::move(m_sounds));
	return true;
}

bool Screen_Loading::apply_effects(clock::time_point)
{
	hb::client::load_effect_sprites(m_game->m_effect_sprites);

	m_game->m_effect_manager->set_effect_sprites(m_game->m_effect_sprites);
	weather_manager::get().set_dependencies(*m_game->m_Renderer, m_game->m_effect_sprites, m_game->m_Camera);
	weather_manager::get().set_map_data(m_game->m_map_data.get());
	return true;
}
