#include "performance_monitor.h"
#include "ui_edges.h"
#include "config_manager.h"
#include "game_fonts.h"
#include "common_types.h"
#include "renderer.h"
#include "text_lib.h"
#include "render_constants.h"
#include "input.h"
#include "localization.h"
#include <string_view>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>

// The top status bar (and its FRAME breakdown) keeps the thin regular Tahoma (user, 2026-11-27: "The top bar
// can remain the thin tahoma font"). Drawn as runs in that face at the size the
// bundled font drew it (the TTF size less 2, GDI to FreeType), placed as draw_text / draw_text_aligned placed it.
constexpr const char* status_face_path = hb::shared::text::bundled_font_path;

namespace hb::client::performance_text
{
	struct status_font
	{
		hb::shared::text::ITextRenderer* renderer = nullptr;
		hb::shared::text::text_run run;
	};
}

static hb::client::performance_text::status_font get_status_font(int font_size)
{
	static int face = -2;   // -2 = not loaded yet
	hb::shared::text::ITextRenderer* renderer = hb::shared::text::GetTextRenderer();
	if (!renderer)
		return {};
	if (face == -2)
		face = renderer->load_face(status_face_path);
	if (face < 0)
		return {};
	return {renderer, {face, font_size > 2 ? font_size - 2 : font_size, 0.0f}};
}

static int status_text_width(std::string_view text, int font_size)
{
	const hb::client::performance_text::status_font f = get_status_font(font_size);
	if (!f.renderer)
		return 0;
	const hb::shared::text::ink_box ink = f.renderer->measure_run(text, f.run);
	return static_cast<int>(ink.right - ink.left);
}

// Opaque text with an optional black drop shadow +1 px right and down (d-034), its line box's top-left at (x, y)
static void draw_status_text(int x, int y, std::string_view text, hb::shared::render::Color color, bool shadow, int font_size)
{
	const hb::client::performance_text::status_font f = get_status_font(font_size);
	if (!f.renderer)
		return;
	color.a = 255;
	if (shadow)
		f.renderer->draw_run(static_cast<float>(x), static_cast<float>(y), 1, 1, text, f.run, hb::shared::render::Color::Black());
	f.renderer->draw_run(static_cast<float>(x), static_cast<float>(y), 0, 0, text, f.run, color);
}

// The ink left-aligned at x and centred vertically in y..y + height, as draw_text_aligned(MiddleLeft) placed it
static void draw_status_text_middle_left(int x, int y, int height, std::string_view text, const hb::shared::render::Color& color,
	int font_size)
{
	const hb::client::performance_text::status_font f = get_status_font(font_size);
	if (!f.renderer)
		return;
	const hb::shared::text::ink_box ink = f.renderer->measure_run(text, f.run);
	const float draw_x = static_cast<float>(x) - ink.left;
	const float draw_y = static_cast<float>(y) + (static_cast<float>(height) - (ink.bottom - ink.top)) / 2.0f - ink.top;
	draw_status_text(static_cast<int>(draw_x + 0.5f), static_cast<int>(draw_y + 0.5f), text, color, true, font_size);
}

// ============================================================================
// FrameTiming implementation
// ============================================================================

FrameTiming::TimePoint FrameTiming::s_frameStart;
FrameTiming::TimePoint FrameTiming::s_lastFrame;

double FrameTiming::s_deltaTime = 0.0;
double FrameTiming::s_accumulator = 0.0;
uint32_t FrameTiming::s_profileFrameCount = 0;

bool FrameTiming::s_profilingEnabled = false;
int FrameTiming::s_profilingRequest = -1;
FrameTiming::TimePoint FrameTiming::s_stageStart[FrameTiming::STAGE_COUNT];
double FrameTiming::s_stageTimeMS[FrameTiming::STAGE_COUNT] = { 0 };
double FrameTiming::s_stageAccumMS[FrameTiming::STAGE_COUNT] = { 0 };
double FrameTiming::s_stageAvgMS[FrameTiming::STAGE_COUNT] = { 0 };

hb::shared::render::IRenderer* FrameTiming::s_draw_source = nullptr;
FrameTiming::draw_count FrameTiming::s_stageDrawStart[FrameTiming::STAGE_COUNT];
FrameTiming::draw_count FrameTiming::s_stageDraws[FrameTiming::STAGE_COUNT];
FrameTiming::draw_count FrameTiming::s_stageDrawAccum[FrameTiming::STAGE_COUNT];
double FrameTiming::s_stageAvgDraws[FrameTiming::STAGE_COUNT] = { 0 };
double FrameTiming::s_stageAvgSwitches[FrameTiming::STAGE_COUNT] = { 0 };
double FrameTiming::s_stageAvgTextDraws[FrameTiming::STAGE_COUNT] = { 0 };
double FrameTiming::s_stageAvgTextMS[FrameTiming::STAGE_COUNT] = { 0 };
FrameTiming::TimePoint FrameTiming::s_excludedStart;
FrameTiming::draw_count FrameTiming::s_excludedDrawStart;
double FrameTiming::s_excludedMS = 0.0;
bool FrameTiming::s_excludedOpen = false;
FrameTiming::draw_count FrameTiming::s_excludedDraws;

void FrameTiming::clear_stages()
{
	s_profileFrameCount = 0;
	std::fill(s_stageTimeMS, s_stageTimeMS + STAGE_COUNT, 0.0);
	std::fill(s_stageAccumMS, s_stageAccumMS + STAGE_COUNT, 0.0);
	std::fill(s_stageAvgMS, s_stageAvgMS + STAGE_COUNT, 0.0);
	std::fill(s_stageDraws, s_stageDraws + STAGE_COUNT, draw_count{});
	std::fill(s_stageDrawAccum, s_stageDrawAccum + STAGE_COUNT, draw_count{});
	std::fill(s_stageAvgDraws, s_stageAvgDraws + STAGE_COUNT, 0.0);
	std::fill(s_stageAvgSwitches, s_stageAvgSwitches + STAGE_COUNT, 0.0);
	std::fill(s_stageAvgTextDraws, s_stageAvgTextDraws + STAGE_COUNT, 0.0);
	std::fill(s_stageAvgTextMS, s_stageAvgTextMS + STAGE_COUNT, 0.0);
}

FrameTiming::draw_count FrameTiming::draw_count::since(const draw_count& start) const
{
	return {draws - start.draws, switches - start.switches, text_draws - start.text_draws, text_ms - start.text_ms};
}

FrameTiming::draw_count& FrameTiming::draw_count::operator+=(const draw_count& more)
{
	draws += more.draws;
	switches += more.switches;
	text_draws += more.text_draws;
	text_ms += more.text_ms;
	return *this;
}

void FrameTiming::initialize()
{
	s_lastFrame = Clock::now();
	s_deltaTime = 0.0;
	s_accumulator = 0.0;
	s_profilingEnabled = false;
	clear_stages();
}

void FrameTiming::set_draw_source(hb::shared::render::IRenderer* renderer)
{
	s_draw_source = renderer;
}

FrameTiming::draw_count FrameTiming::read_draws()
{
	draw_count now;
	if (s_draw_source)
	{
		s_draw_source->flush_ui_batch();
		const hb::shared::render::draw_stats stats = s_draw_source->get_draw_stats();
		now = {stats.draws, stats.texture_switches, stats.text_draws, 0.0};
	}
	if (const hb::shared::text::ITextRenderer* text = hb::shared::text::GetTextRenderer())
		now.text_ms = text->get_text_stats().ms;
	return now;
}

void FrameTiming::begin_frame()
{
	s_frameStart = Clock::now();

	auto elapsed = std::chrono::duration<double>(s_frameStart - s_lastFrame);
	s_deltaTime = elapsed.count();

	if (s_deltaTime > 0.1) s_deltaTime = 0.1;

	if (s_profilingRequest >= 0)
	{
		set_profiling_enabled(s_profilingRequest != 0);
		s_profilingRequest = -1;
	}

	if (s_profilingEnabled)
	{
		std::fill(s_stageTimeMS, s_stageTimeMS + STAGE_COUNT, 0.0);
		std::fill(s_stageDraws, s_stageDraws + STAGE_COUNT, draw_count{});
		s_excludedMS = 0.0;
		s_excludedDraws = {};
		// The text renderer may come up after profiling is turned on
		if (hb::shared::text::ITextRenderer* text = hb::shared::text::GetTextRenderer())
			text->set_text_timing(true);
		begin_profile(ProfileStage::FrameTotal);
	}
}

void FrameTiming::begin_excluded()
{
	// A second begin while one is open would restart the span and lose what it held
	if (!s_profilingEnabled || s_excludedOpen)
		return;
	s_excludedOpen = true;
	s_excludedDrawStart = read_draws();   // the game's queued quads stay counted
	s_excludedStart = Clock::now();
}

void FrameTiming::end_excluded()
{
	// Only the end of an open span counts: a stray end would subtract a stale start
	if (!s_excludedOpen)
		return;
	s_excludedOpen = false;
	const draw_count drawn = read_draws();   // the span's own queued quads go with it
	s_excludedMS += std::chrono::duration<double, std::milli>(Clock::now() - s_excludedStart).count();
	s_excludedDraws += drawn.since(s_excludedDrawStart);
}

void FrameTiming::end_frame(bool rendered)
{
	// End total frame profiling, for drawn frames only (an update-only tick under the background throttle is not one)
	if (s_profilingEnabled && rendered)
	{
		end_profile(ProfileStage::FrameTotal);
		const int total = static_cast<int>(ProfileStage::FrameTotal);
		s_stageTimeMS[total] = (std::max)(0.0, s_stageTimeMS[total] - s_excludedMS);
		draw_count& frame = s_stageDraws[total];
		frame.draws -= (std::min)(s_excludedDraws.draws, frame.draws);
		frame.switches -= (std::min)(s_excludedDraws.switches, frame.switches);
		frame.text_draws -= (std::min)(s_excludedDraws.text_draws, frame.text_draws);
		frame.text_ms = (std::max)(0.0, frame.text_ms - s_excludedDraws.text_ms);

		for (int i = 0; i < STAGE_COUNT; i++)
		{
			s_stageAccumMS[i] += s_stageTimeMS[i];
			s_stageDrawAccum[i] += s_stageDraws[i];
		}
		s_profileFrameCount++;
	}

	s_lastFrame = s_frameStart;
	s_accumulator += s_deltaTime;

	// Cap accumulator to prevent drift after long pauses (e.g., debugger, system sleep)
	if (s_accumulator > 2.0) s_accumulator = 0.0;

	// update profile averages every second
	if (s_accumulator >= 1.0)
	{
		s_accumulator -= 1.0;

		if (s_profilingEnabled && s_profileFrameCount > 0)
		{
			for (int i = 0; i < STAGE_COUNT; i++)
			{
				s_stageAvgMS[i] = s_stageAccumMS[i] / s_profileFrameCount;
				s_stageAccumMS[i] = 0.0;
				s_stageAvgDraws[i] = static_cast<double>(s_stageDrawAccum[i].draws) / s_profileFrameCount;
				s_stageAvgSwitches[i] = static_cast<double>(s_stageDrawAccum[i].switches) / s_profileFrameCount;
				s_stageAvgTextDraws[i] = static_cast<double>(s_stageDrawAccum[i].text_draws) / s_profileFrameCount;
				s_stageAvgTextMS[i] = s_stageDrawAccum[i].text_ms / s_profileFrameCount;
				s_stageDrawAccum[i] = {};
			}
			s_profileFrameCount = 0;
		}
	}
}

double FrameTiming::get_delta_time()
{
	return s_deltaTime;
}

double FrameTiming::get_delta_time_ms()
{
	return s_deltaTime * 1000.0;
}

void FrameTiming::set_profiling_enabled(bool enabled)
{
	if (enabled && !s_profilingEnabled)
		clear_stages();
	s_profilingEnabled = enabled;
	if (hb::shared::text::ITextRenderer* text = hb::shared::text::GetTextRenderer())
		text->set_text_timing(enabled);
}

void FrameTiming::request_profiling(bool enabled)
{
	s_profilingRequest = (enabled != s_profilingEnabled) ? (enabled ? 1 : 0) : -1;
}

bool FrameTiming::is_profiling_enabled()
{
	return s_profilingEnabled;
}

void FrameTiming::begin_profile(ProfileStage stage)
{
	if (!s_profilingEnabled) return;
	int idx = static_cast<int>(stage);
	if (idx >= 0 && idx < STAGE_COUNT)
	{
		s_stageDrawStart[idx] = read_draws();
		s_stageStart[idx] = Clock::now();
	}
}

void FrameTiming::end_profile(ProfileStage stage)
{
	if (!s_profilingEnabled) return;
	int idx = static_cast<int>(stage);
	if (idx >= 0 && idx < STAGE_COUNT)
	{
		const draw_count drawn = read_draws();   // the flush it makes is the stage's own work, so it is timed
		auto now = Clock::now();
		auto elapsed = std::chrono::duration<double, std::milli>(now - s_stageStart[idx]);
		s_stageTimeMS[idx] += elapsed.count();  // += allows nested/multiple calls
		s_stageDraws[idx] += drawn.since(s_stageDrawStart[idx]);
	}
}

double FrameTiming::get_profile_avg_text_draws(ProfileStage stage)
{
	const int idx = static_cast<int>(stage);
	return idx >= 0 && idx < STAGE_COUNT ? s_stageAvgTextDraws[idx] : 0.0;
}

double FrameTiming::get_profile_avg_text_ms(ProfileStage stage)
{
	const int idx = static_cast<int>(stage);
	return idx >= 0 && idx < STAGE_COUNT ? s_stageAvgTextMS[idx] : 0.0;
}

double FrameTiming::get_profile_avg_draws(ProfileStage stage)
{
	const int idx = static_cast<int>(stage);
	return idx >= 0 && idx < STAGE_COUNT ? s_stageAvgDraws[idx] : 0.0;
}

double FrameTiming::get_profile_avg_switches(ProfileStage stage)
{
	const int idx = static_cast<int>(stage);
	return idx >= 0 && idx < STAGE_COUNT ? s_stageAvgSwitches[idx] : 0.0;
}

double FrameTiming::get_profile_time_ms(ProfileStage stage)
{
	int idx = static_cast<int>(stage);
	if (idx >= 0 && idx < STAGE_COUNT)
		return s_stageTimeMS[idx];
	return 0.0;
}

double FrameTiming::get_profile_avg_time_ms(ProfileStage stage)
{
	int idx = static_cast<int>(stage);
	if (idx >= 0 && idx < STAGE_COUNT)
		return s_stageAvgMS[idx];
	return 0.0;
}

std::string_view FrameTiming::get_stage_name(ProfileStage stage)
{
	switch (stage)
	{
	case ProfileStage::update:           return hb::client::tr("ui.performance.stage.update");
	case ProfileStage::ClearBuffer:      return hb::client::tr("ui.performance.stage.clear_buffer");
	case ProfileStage::draw_background:   return hb::client::tr("ui.performance.stage.background");
	case ProfileStage::draw_effect_lights: return hb::client::tr("ui.performance.stage.lights");
	case ProfileStage::draw_objects:      return hb::client::tr("ui.performance.stage.objects");
	case ProfileStage::draw_effects:      return hb::client::tr("ui.performance.stage.effects");
	case ProfileStage::DrawWeather:      return hb::client::tr("ui.performance.stage.weather");
	case ProfileStage::DrawChat:         return hb::client::tr("ui.performance.stage.chat");
	case ProfileStage::DrawDialogs:      return hb::client::tr("ui.performance.stage.dialogs");
	case ProfileStage::DrawMisc:         return hb::client::tr("ui.performance.stage.misc");
	case ProfileStage::Flip:             return hb::client::tr("ui.performance.stage.flip");
	case ProfileStage::FrameTotal:       return hb::client::tr("ui.performance.stage.total");
	default:                             return hb::client::tr("ui.performance.stage.unknown");
	}
}

// ============================================================================
// performance_monitor implementation
// ============================================================================

performance_monitor& performance_monitor::get()
{
	static performance_monitor instance;
	return instance;
}

void performance_monitor::update_history()
{
	double dt = FrameTiming::get_delta_time();     // seconds
	double ms = FrameTiming::get_delta_time_ms();  // milliseconds

	m_accum_ms += ms;
	m_accum_frames++;
	m_accum_timer += dt;

	if (m_accum_timer >= 0.1)
	{
		double avg = (m_accum_frames > 0) ? (m_accum_ms / m_accum_frames) : 0.0;
		m_frame_history[m_history_write] = avg;
		m_history_write = (m_history_write + 1) % graph_history_size;
		if (m_history_write == 0)
			m_history_filled = true;

		m_accum_ms = 0.0;
		m_accum_frames = 0;
		m_accum_timer -= 0.1;
	}
}

void performance_monitor::render(hb::shared::render::IRenderer* renderer, int latency_ms)
{
	// The overlay measures the game, never itself (HH-0618 G4)
	FrameTiming::begin_excluded();
	draw_overlay(renderer, latency_ms);
	FrameTiming::end_excluded();
}

void performance_monitor::draw_overlay(hb::shared::render::IRenderer* renderer, int latency_ms)
{
	auto& config = config_manager::get();
	bool show_fps = config.is_show_fps_enabled();
	bool show_latency = config.is_show_latency_enabled();
	bool show_profiling = FrameTiming::is_profiling_enabled();
	// The FRAME item is the panel's hover trigger: non-Debug builds show it with the FPS bar even before profiling runs
	bool show_frame = show_profiling;
#ifndef _DEBUG
	show_frame = show_frame || show_fps;
#endif

	if (show_profiling)
		update_history();

	if (!show_fps && !show_latency && !show_frame)
	{
#ifndef _DEBUG
		// The bar went away with the panel open: stop profiling too
		m_hover_active = false;
		FrameTiming::request_profiling(false);
#endif
		return;
	}

	std::vector<bar_item> items;

	if (show_fps)
	{
		uint32_t fps = renderer->get_fps();
		std::string text = hb::client::tr("ui.performance.bar.fps", {{"fps", std::to_string(fps)}});

		hb::shared::render::Color color;
		if (fps >= 50)      color = {100, 255, 100};
		else if (fps >= 30) color = {255, 255, 100};
		else                color = {255, 100, 100};

		int w = status_text_width(text.c_str(), font_size);
		items.push_back({std::move(text), color, w, 0});
	}

	if (show_latency)
	{
		std::string text;
		hb::shared::render::Color color;

		if (latency_ms >= 0)
		{
			text = hb::client::tr("ui.performance.bar.ping", {{"milliseconds", std::to_string(latency_ms)}});
			if (latency_ms < 80)       color = {100, 255, 100};
			else if (latency_ms < 150)  color = {255, 255, 100};
			else                        color = {255, 100, 100};
		}
		else
		{
			text = hb::client::tr("ui.performance.bar.ping_unavailable");
			color = {120, 120, 120};
		}

		int w = status_text_width(text.c_str(), font_size);
		items.push_back({std::move(text), color, w, 0});
	}

	// Frame time (total) — hoverable to expand profiling breakdown
	int frame_item_idx = -1;
	if (show_frame)
	{
		double total_ms = FrameTiming::get_profile_avg_time_ms(ProfileStage::FrameTotal);
		int whole = static_cast<int>(total_ms);
		int frac = static_cast<int>((total_ms - whole) * 10);
		std::string text = show_profiling
			? hb::client::tr("ui.performance.bar.frame", {{"whole", std::to_string(whole)}, {"tenths", std::to_string(frac)}})
			: hb::client::tr("ui.performance.bar.frame_unavailable");

		hb::shared::render::Color color{200, 220, 255};
		int w = status_text_width(text.c_str(), font_size);
		frame_item_idx = static_cast<int>(items.size());
		items.push_back({std::move(text), color, w, 0});
	}

	if (items.empty())
		return;

	const hb::client::window_edges edges = hb::client::ui_edges();
	int x = edges.left + bar_padding_x;
	for (auto& item : items)
	{
		item.x = x;
		x += item.width + item_margin;
	}

	int vw = RENDER_LOGICAL_WIDTH();
	renderer->draw_rect_filled_to_edges(0, 0, vw, bar_height, hb::shared::render::Color(0, 0, 0, 160));

	renderer->draw_rect_filled_to_edges(0, bar_height - 1, vw, 1, hb::shared::render::Color(255, 255, 255, 20));

	bool was_hover = m_hover_active;
	m_hover_active = false;

	if (frame_item_idx >= 0)
	{
		const auto& fi = items[frame_item_idx];
		int mx = hb::shared::input::get_mouse_x();
		int my = hb::shared::input::get_mouse_y();

		// Trigger: the frame time text area in the bar
		bool in_trigger = hb::shared::input::point_in_rect(
			mx, my, fi.x - 4, 0, fi.width + 8, bar_height);

		// Panel area: only check if panel was already open (prevents side-entry)
		bool in_panel = false;
		if (was_hover)
		{
			const int ppx = edges.clamp_x(fi.x - 4, panel_width);
			in_panel = hb::shared::input::point_in_rect(mx, my, ppx, bar_height, panel_width, panel_height);
		}

		m_hover_active = in_trigger || in_panel;
	}
#ifndef _DEBUG
	// Release and other builds profile only while the panel is open, so a closed panel costs nothing
	FrameTiming::request_profiling(m_hover_active);
#endif

	if (m_hover_active && frame_item_idx >= 0)
	{
		const auto& fi = items[frame_item_idx];
		renderer->draw_rect_filled(fi.x - 4, 0, fi.width + 8, bar_height,
		                           hb::shared::render::Color(255, 255, 255, 20));
	}

	for (size_t i = 1; i < items.size(); i++)
	{
		int sep_x = items[i - 1].x + items[i - 1].width + item_margin / 2;
		renderer->draw_rect_filled(sep_x, 4, 1, bar_height - 8,
		                           hb::shared::render::Color(255, 255, 255, 30));
	}

	for (const auto& item : items)
		draw_status_text_middle_left(item.x, 0, bar_height, item.text.c_str(), item.color, font_size);

	if (m_hover_active && frame_item_idx >= 0)
	{
		render_hover_panel(renderer, items[frame_item_idx].x - 4);
	}
}

void performance_monitor::render_hover_panel(hb::shared::render::IRenderer* renderer, int anchor_x)
{
	// Per-stage colors for legend swatches and text
	static constexpr hb::shared::render::Color stage_colors[] = {
		{100, 180, 255},   // update
		{180, 180, 180},   // ClearBuffer
		{80, 200, 80},     // draw_background
		{255, 220, 80},    // draw_effect_lights
		{255, 140, 60},    // draw_objects
		{200, 80, 200},    // draw_effects
		{80, 180, 220},    // DrawWeather
		{220, 220, 100},   // DrawChat
		{140, 200, 140},   // DrawDialogs
		{200, 160, 120},   // DrawMisc
		{255, 100, 100},   // Flip
	};

	int py = bar_height;

	// Clamp to the window (the same rule as the hover test)
	const int px = hb::client::ui_edges().clamp_x(anchor_x, panel_width);

	renderer->draw_rect_filled(px, py, panel_width, panel_height,
	                           hb::shared::render::Color(0, 0, 0, 210));

	renderer->draw_rect_filled(px, py, panel_width, 1,
	                           hb::shared::render::Color(255, 255, 255, 25));

	int gx = px + panel_padding;
	int gy = py + panel_padding;

	renderer->draw_rect_filled(gx, gy, graph_width, graph_height,
	                           hb::shared::render::Color(10, 10, 20, 200));

	// Determine visible sample count and dynamic Y-axis scale
	int sample_count = m_history_filled ? graph_history_size : m_history_write;
	double max_ms = 0.0;
	for (int i = 0; i < sample_count; i++)
		max_ms = std::max(max_ms, m_frame_history[i]);
	// Floor is always 0, ceiling rounds up to nearest 5ms (minimum 5ms)
	max_ms = std::ceil(max_ms / 5.0) * 5.0;
	if (max_ms < 5.0) max_ms = 5.0;

	// Reference lines: 60fps (16.7ms) and 30fps (33.3ms)
	auto draw_ref_line = [&](double ms_val, hb::shared::render::Color color)
	{
		if (ms_val > max_ms) return;
		int ry = gy + graph_height - static_cast<int>((ms_val / max_ms) * graph_height);
		ry = std::clamp(ry, gy, gy + graph_height - 1);
		renderer->draw_line(gx, ry, gx + graph_width, ry, color);
	};

	draw_ref_line(16.67, {80, 200, 80, 60});   // 60fps — green
	draw_ref_line(33.33, {255, 100, 100, 60});  // 30fps — red

	const hb::shared::render::Color ref_color{180, 180, 180};
	if (16.67 <= max_ms)
	{
		int ry60 = gy + graph_height - static_cast<int>((16.67 / max_ms) * graph_height);
		draw_status_text(gx + 2, ry60 - panel_line_height, hb::client::tr("ui.performance.graph.guide_60_fps"), ref_color, false, font_size);
	}
	if (33.33 <= max_ms)
	{
		int ry30 = gy + graph_height - static_cast<int>((33.33 / max_ms) * graph_height);
		draw_status_text(gx + 2, ry30 - panel_line_height, hb::client::tr("ui.performance.graph.guide_30_fps"), ref_color, false, font_size);
	}

	if (sample_count >= 2)
	{
		hb::shared::render::Color line_color{120, 200, 255};
		for (int i = 1; i < sample_count; i++)
		{
			// Ring buffer index: oldest sample first
			int idx0, idx1;
			if (m_history_filled)
			{
				idx0 = (m_history_write + i - 1) % graph_history_size;
				idx1 = (m_history_write + i) % graph_history_size;
			}
			else
			{
				idx0 = i - 1;
				idx1 = i;
			}

			double ms0 = m_frame_history[idx0];
			double ms1 = m_frame_history[idx1];

			// Map to pixel coordinates
			int x0 = gx + static_cast<int>(static_cast<double>(i - 1) / (sample_count - 1) * (graph_width - 1));
			int x1 = gx + static_cast<int>(static_cast<double>(i) / (sample_count - 1) * (graph_width - 1));
			int y0 = gy + graph_height - 1 - static_cast<int>((ms0 / max_ms) * (graph_height - 1));
			int y1 = gy + graph_height - 1 - static_cast<int>((ms1 / max_ms) * (graph_height - 1));
			y0 = std::clamp(y0, gy, gy + graph_height - 1);
			y1 = std::clamp(y1, gy, gy + graph_height - 1);

			renderer->draw_line(x0, y0, x1, y1, line_color);
		}
	}

	// Graph outline
	renderer->draw_rect_outline(gx, gy, graph_width, graph_height,
	                            hb::shared::render::Color(255, 255, 255, 30));

	const hb::shared::render::Color text_color{220, 220, 230};

	int tx = px + panel_padding;
	int ty = gy + graph_height + 8;

	// Columns: time, draw calls, texture switches, and the part of the time and the draws that was text (per drawn frame,
	// averaged over about a second)
	const int ms_col = tx + 74;
	const int draws_col = tx + 114;
	const int switches_col = tx + 152;
	const int text_ms_col = tx + 194;
	const int text_draws_col = tx + 240;
	const hb::shared::render::Color header_color{150, 150, 160};
	draw_status_text(ms_col, ty, hb::client::tr("ui.performance.column.milliseconds"), header_color, true, font_size);
	draw_status_text(draws_col, ty, hb::client::tr("ui.performance.column.draws"), header_color, true, font_size);
	draw_status_text(switches_col, ty, hb::client::tr("ui.performance.column.texture_switches"), header_color, true, font_size);
	draw_status_text(text_ms_col, ty, hb::client::tr("ui.performance.column.text_milliseconds"), header_color, true, font_size);
	draw_status_text(text_draws_col, ty, hb::client::tr("ui.performance.column.text_draws"), header_color, true, font_size);
	ty += panel_line_height;

	struct row_values
	{
		double ms = 0.0, draws = 0.0, switches = 0.0, text_ms = 0.0, text_draws = 0.0;
	};
	const auto values_of = [](ProfileStage stage) -> row_values
	{
		return {FrameTiming::get_profile_avg_time_ms(stage), FrameTiming::get_profile_avg_draws(stage),
			FrameTiming::get_profile_avg_switches(stage), FrameTiming::get_profile_avg_text_ms(stage),
			FrameTiming::get_profile_avg_text_draws(stage)};
	};
	// show_ms false: the row has no time of its own (Other)
	const auto draw_row = [&](std::string_view name, const hb::shared::render::Color& name_color, const row_values& v,
		const hb::shared::render::Color& value_color, bool show_ms)
	{
		draw_status_text(tx + 12, ty, name, name_color, true, font_size);
		if (show_ms)
			draw_status_text(ms_col, ty, std::format("{:.2f}", v.ms), value_color, true, font_size);
		draw_status_text(draws_col, ty, std::format("{}", std::lround(v.draws)), value_color, true, font_size);
		draw_status_text(switches_col, ty, std::format("{}", std::lround(v.switches)), value_color, true, font_size);
		draw_status_text(text_ms_col, ty, std::format("{:.2f}", v.text_ms), value_color, true, font_size);
		draw_status_text(text_draws_col, ty, std::format("{}", std::lround(v.text_draws)), value_color, true, font_size);
		ty += panel_line_height;
	};

	row_values staged;
	for (int i = 0; i < breakdown_rows; i++)
	{
		const ProfileStage stage = static_cast<ProfileStage>(i);
		const row_values v = values_of(stage);
		staged.draws += v.draws;
		staged.switches += v.switches;
		staged.text_ms += v.text_ms;
		staged.text_draws += v.text_draws;
		renderer->draw_rect_filled(tx, ty + 2, 8, 8, stage_colors[i]);
		draw_row(FrameTiming::get_stage_name(stage), stage_colors[i], v, text_color, true);
	}

	// Work outside every stage (the cursor, fades, screens without stages; never this overlay): the total less the stages' sum
	const row_values total = values_of(ProfileStage::FrameTotal);
	const row_values other{0.0, (std::max)(0.0, total.draws - staged.draws), (std::max)(0.0, total.switches - staged.switches),
		(std::max)(0.0, total.text_ms - staged.text_ms), (std::max)(0.0, total.text_draws - staged.text_draws)};
	draw_row(hb::client::tr("ui.performance.stage.other"), hb::shared::render::Color{160, 160, 160}, other, text_color, false);

	renderer->draw_rect_filled(tx, ty, graph_width, 1,
	                           hb::shared::render::Color(255, 255, 255, 30));
	ty += 4;

	const hb::shared::render::Color total_color{255, 255, 200};
	draw_row(hb::client::tr("ui.performance.stage.total"), total_color, total, total_color, true);
}
