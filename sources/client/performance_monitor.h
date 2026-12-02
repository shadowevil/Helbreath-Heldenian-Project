#pragma once
 
#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include "primitive_types.h"

namespace hb::shared::render { class IRenderer; }

// Profiling stage IDs; add new stages here
enum class ProfileStage {
	update,              // UpdateScreen logic
	ClearBuffer,         // ClearBackB4
	draw_background,     // Map tiles
	draw_effect_lights,  // Lighting effects
	draw_objects,        // Characters, NPCs, items
	draw_effects,        // Particle effects
	DrawWeather,         // Weather effects
	DrawChat,            // Chat messages
	DrawDialogs,         // Dialog boxes/UI
	DrawMisc,            // Misc rendering (tooltips, cursor, etc.)
	Flip,                // flip to display
	FrameTotal,          // Total frame time
	COUNT                // Must be last
};

/// <summary>Per-frame delta timing and per-stage profiling.</summary>
/// <tags>frame, timing, delta, profiling, fps</tags>
/// <remarks>FPS and frame counting are engine-side (hb::shared::render::IRenderer::get_fps). Call initialize() once at
/// startup; bracket each game-loop pass with begin_frame() and end_frame(rendered); bracket a stage with
/// begin_profile(stage) and end_profile(stage), then read get_profile_time_ms(stage). The delta is clamped to 0.1 s
/// so a debugger pause does not spiral.</remarks>
class FrameTiming
{
public:
	static void initialize();
	static void begin_frame();
	static void end_frame(bool rendered);  // rendered: the iteration drew a frame (its profile counts)

	static double get_delta_time();        // Seconds since last frame
	static double get_delta_time_ms();     // Milliseconds since last frame

	static void set_profiling_enabled(bool enabled);
	static bool is_profiling_enabled();
	/// <summary>Turns profiling on or off at the next begin_frame, so no frame is measured from its middle (the panel
	/// switches it in non-Debug builds while it draws).</summary>
	/// <tags>profiler, release builds</tags>
	static void request_profiling(bool enabled);
	static void begin_profile(ProfileStage stage);
	static void end_profile(ProfileStage stage);
	static double get_profile_time_ms(ProfileStage stage);      // Current frame time
	static double get_profile_avg_time_ms(ProfileStage stage);  // Averaged over ~1 second
	static std::string_view get_stage_name(ProfileStage stage);

	/// <summary>The renderer whose draw calls the stages count (IRenderer::get_draw_stats); nullptr counts none.</summary>
	/// <tags>draw calls, texture switches, profiler</tags>
	/// <remarks>Each stage flushes the renderer's UI batch at its end, so its queued quads count, and take their time, in
	/// the stage that queued them.</remarks>
	static void set_draw_source(hb::shared::render::IRenderer* renderer);
	/// <summary>Draw calls and texture switches per drawn frame, averaged like get_profile_avg_time_ms.</summary>
	static double get_profile_avg_draws(ProfileStage stage);
	static double get_profile_avg_switches(ProfileStage stage);
	/// <summary>The part of the stage's draws and ms that was text (the text renderer's calls, glyph page builds included),
	/// averaged the same way.</summary>
	/// <tags>profiler, text timing</tags>
	static double get_profile_avg_text_draws(ProfileStage stage);
	static double get_profile_avg_text_ms(ProfileStage stage);

	/// <summary>Brackets work the profile must not see (the performance overlay itself, HH-0618 G4): its time, draws
	/// and switches are taken out of FrameTotal, so no stage, Other or Total counts them. Call outside every stage.
	/// Pairs do not nest: a begin while one is open, and an end with none open, are ignored.</summary>
	/// <tags>profiler, overlay, exclusion</tags>
	static void begin_excluded();
	static void end_excluded();

private:
	using Clock = std::chrono::steady_clock;
	using TimePoint = std::chrono::steady_clock::time_point;

	static TimePoint s_frameStart;        // Frame start time
	static TimePoint s_lastFrame;         // Previous frame start

	static double s_deltaTime;            // Current delta in seconds
	static double s_accumulator;          // Time accumulator for profile averaging
	static uint32_t s_profileFrameCount;  // Frames accumulated for averaging

	static constexpr int STAGE_COUNT = static_cast<int>(ProfileStage::COUNT);
	static bool s_profilingEnabled;
	static int s_profilingRequest;        // -1 none, else the state request_profiling asked for
	static TimePoint s_stageStart[STAGE_COUNT];
	static double s_stageTimeMS[STAGE_COUNT];     // Current frame timing
	static double s_stageAccumMS[STAGE_COUNT];    // Accumulated for averaging
	static double s_stageAvgMS[STAGE_COUNT];      // Averaged timing (updated each second)

	/// <summary>One stage's draw calls and texture switches, and the part of its draws and time that was text: a running
	/// count, or the totals read at its start.</summary>
	struct draw_count
	{
		uint64_t draws = 0;
		uint64_t switches = 0;
		uint64_t text_draws = 0;
		double text_ms = 0.0;   // in the text renderer's calls (ITextRenderer::get_text_stats)

		/// <summary>The counts from start to this (both read with read_draws).</summary>
		draw_count since(const draw_count& start) const;
		draw_count& operator+=(const draw_count& more);
	};
	/// <summary>Zeroes every stage's timing and draw counts: this frame's, the accumulated and the averages.</summary>
	static void clear_stages();
	/// <summary>The draw source's totals now, after flushing its UI batch, and the text renderer's time; zero without them.</summary>
	static draw_count read_draws();
	static hb::shared::render::IRenderer* s_draw_source;
	static draw_count s_stageDrawStart[STAGE_COUNT];
	static draw_count s_stageDraws[STAGE_COUNT];       // Current frame
	static draw_count s_stageDrawAccum[STAGE_COUNT];   // Accumulated for averaging
	static double s_stageAvgDraws[STAGE_COUNT];
	static double s_stageAvgSwitches[STAGE_COUNT];
	static double s_stageAvgTextDraws[STAGE_COUNT];
	static double s_stageAvgTextMS[STAGE_COUNT];

	// The excluded span open now, and this frame's excluded totals (begin_excluded)
	static TimePoint s_excludedStart;
	static draw_count s_excludedDrawStart;
	static double s_excludedMS;
	static bool s_excludedOpen;   // between begin_excluded and its end_excluded
	static draw_count s_excludedDraws;
};

/// <summary>Compact overlay bar at the top of the viewport showing FPS, latency and frame timing as float-left items.</summary>
/// <tags>fps, latency, profiling, overlay</tags>
/// <remarks>Hovering the frame time item expands a profiling panel with a stacked bar graph and per-stage timing.</remarks>
class performance_monitor
{
public:
	static performance_monitor& get();

	/// <summary>Renders the bar overlay and the optional hover panel; call after all game/UI content, before cursor and flip.</summary>
	/// <tags>overlay, render</tags>
	void render(hb::shared::render::IRenderer* renderer, int latency_ms);

private:
	performance_monitor() = default;
	~performance_monitor() = default;
	performance_monitor(const performance_monitor&) = delete;
	performance_monitor& operator=(const performance_monitor&) = delete;

	static constexpr int bar_height = 18;
	static constexpr int item_margin = 12;
	static constexpr int bar_padding_x = 8;
	static constexpr int font_size = 11;

	static constexpr int panel_padding = 10;
	static constexpr int panel_line_height = 12;
	static constexpr int graph_height = 60;
	static constexpr int graph_width = 280;
	static constexpr int graph_history_size = 120; // seconds of history for line graph

	// The hover panel: the graph, a column header, a row per stage (FrameTotal excluded), a row for draws outside every
	// stage, a rule and the total
	static constexpr int breakdown_rows = static_cast<int>(ProfileStage::COUNT) - 1;
	static constexpr int panel_width = graph_width + panel_padding * 2;
	static constexpr int panel_height = panel_padding + graph_height + 8 + (breakdown_rows + 2) * panel_line_height
		+ 4 + panel_line_height + panel_padding;

	struct bar_item
	{
		std::string text;
		hb::shared::render::Color color;
		int width = 0;
		int x = 0;
	};

	// Persists across frames for a smooth panel
	bool m_hover_active = false;

	// Ring buffer, one averaged sample per second
	double m_frame_history[graph_history_size] = {};
	int m_history_write = 0;
	bool m_history_filled = false;

	double m_accum_ms = 0.0;
	int m_accum_frames = 0;
	double m_accum_timer = 0.0;

	void update_history();  // Called each frame, pushes averaged sample each second
	/// <summary>The overlay's drawing; render brackets it so the profile never counts it.</summary>
	void draw_overlay(hb::shared::render::IRenderer* renderer, int latency_ms);
	void render_hover_panel(hb::shared::render::IRenderer* renderer, int anchor_x);
};
