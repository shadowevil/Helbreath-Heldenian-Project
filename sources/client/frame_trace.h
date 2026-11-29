#pragma once

// frame_trace.h: a per-drawn-frame ring buffer of frame pacing and world-view state (HH-0141), read through the
// agent bridge's frame_trace command (arm / read / clear). Debug builds only (DEF_CLAUDE_TESTING, d-027).
//
// The frame loop runs one logic update per iteration and draws when a frame is due (every iteration, except under
// the unfocused background throttle): what the updates report (unlock paths, update count) is latched into the
// pending sample and committed with the drawn frame at its present. Texture loads and the pacing spin are counted
// by the renderer as running totals (IRenderer::get_texture_load_count / get_texture_load_ms / get_pacing_spin_ms);
// a sample holds the difference since the previous present, so loads fired from updates and draws alike count.
// One other entity can be followed (arm's object_id): its tile, slide and animation frame as each frame draws them,
// for remote motion (stop-and-go between steps).
// Header-only: one recorder for the process, used from the main thread only.
#include "claude_testing.h"

#ifdef DEF_CLAUDE_TESTING

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace hb::client
{
	// The command unlock paths in Screen_OnGame::on_update, as bits of frame_sample::unlock
	namespace unlock_path
	{
		enum type : std::uint8_t
		{
			movement = 1 << 0,        // path 1: quick-actions move chaining at 95% progress
			rotation = 1 << 1,        // path 2: stop / post-attack unlock
			animation_end = 1 << 2,   // path 3: animation completion
			attack_cooldown = 1 << 3, // path 4: attack cooldown expiry
		};
	}

	struct frame_sample
	{
		std::uint64_t frame = 0;          // drawn frames since arm, from 0
		double at_ms = 0.0;               // present time, ms since arm
		double present_ms = 0.0;          // present to present, as the renderer measured it
		double work_ms = 0.0;             // render start to just before the present call
		double present_call_ms = 0.0;     // time inside the present call (a vsync wait shows here)
		std::uint32_t updates = 0;        // logic updates since the previous drawn frame
		std::uint8_t unlock = 0;          // unlock_path bits fired in those updates

		// world view; in_world false leaves the rest zero
		bool in_world = false;
		std::uint32_t time_sample = 0;    // the game time the frame interpolated motion with (m_cur_time)
		int camera_x = 0;
		int camera_y = 0;
		int camera_dx = 0;                // against the previous drawn world frame
		int camera_dy = 0;
		float camera_fx = 0.0f;           // camera_x/y plus the composite's sub-pixel shift (the exact camera, HH-0239 C3)
		float camera_fy = 0.0f;
		float camera_fdx = 0.0f;          // against the previous drawn world frame
		float camera_fdy = 0.0f;
		bool moving = false;              // the player's tile motion
		float progress = 0.0f;
		float offset_x = 0.0f;
		float offset_y = 0.0f;
		double draw_objects_ms = 0.0;
		double background_ms = 0.0;       // the map tile stage (draw_background)
		std::uint32_t background_draws = 0;  // sprite draw calls it submitted (IRenderer::get_sprite_draw_count)

		// the tracked entity (arm's object_id) as drawn this frame; found false leaves the rest zero
		bool tracked_found = false;
		int tracked_tile_x = 0;           // map tile its slide ends on
		int tracked_tile_y = 0;
		bool tracked_moving = false;
		float tracked_progress = 0.0f;
		float tracked_offset_x = 0.0f;    // slide offset from that tile's centre
		float tracked_offset_y = 0.0f;
		std::int8_t tracked_action = 0;   // the animator's clip and frame
		std::int8_t tracked_anim_frame = 0;

		std::uint32_t texture_loads = 0;  // since the previous present
		double texture_ms = 0.0;
		double pacing_spin_ms = 0.0;      // the frame cap's CPU spin since the previous present
		std::uint64_t resident_gpu_bytes = 0;  // loaded sprite textures at the present
		std::uint64_t resident_cpu_bytes = 0;  // and their collision images
	};

	class frame_trace
	{
	public:
		static constexpr std::size_t default_capacity = 600;  // 10 s at 60 Hz
		static constexpr std::size_t max_capacity = 20000;

		static frame_trace& get()
		{
			static frame_trace instance;
			return instance;
		}

		bool armed() const { return m_armed; }
		std::size_t capacity() const { return m_ring.size(); }
		std::size_t held() const { return m_count; }
		std::uint64_t recorded() const { return m_next_frame; }
		// The entity followed per frame (0 = none); the world screen looks it up only while armed
		std::uint16_t tracked_id() const { return m_armed ? m_tracked_id : 0; }

		/// <summary>Starts recording into an empty ring; the texture and spin totals are the renderer's at this moment.</summary>
		/// <tags>frame pacing, agent bridge</tags>
		void arm(std::size_t capacity, std::uint64_t texture_loads, double texture_ms, double pacing_spin_ms,
			std::uint16_t tracked_id)
		{
			m_pacing_spin_ms = pacing_spin_ms;
			m_tracked_id = tracked_id;
			m_ring.assign(std::clamp<std::size_t>(capacity, 1, max_capacity), frame_sample{});
			m_head = 0;
			m_count = 0;
			m_next_frame = 0;
			m_pending = {};
			m_has_last_camera = false;
			m_texture_loads = texture_loads;
			m_texture_ms = texture_ms;
			m_armed_at = clock::now();
			m_armed = true;
		}

		/// <summary>Stops recording and drops what is held.</summary>
		void clear()
		{
			m_armed = false;
			m_tracked_id = 0;
			m_ring.clear();
			m_ring.shrink_to_fit();
			m_head = 0;
			m_count = 0;
			m_next_frame = 0;
			m_pending = {};
		}

		// ---- hooks (each a no-op while disarmed) ----

		void note_update()
		{
			if (m_armed)
			{
				++m_pending.updates;
			}
		}

		void note_unlock(unlock_path::type path)
		{
			if (m_armed)
			{
				m_pending.unlock |= path;
			}
		}

		/// <summary>Records the world screen's state for the frame being drawn.</summary>
		void note_world(std::uint32_t time_sample, int camera_x, int camera_y, float subpixel_x, float subpixel_y,
			bool moving, float progress, float offset_x, float offset_y)
		{
			if (!m_armed)
			{
				return;
			}
			m_pending.in_world = true;
			m_pending.time_sample = time_sample;
			m_pending.camera_x = camera_x;
			m_pending.camera_y = camera_y;
			m_pending.camera_fx = static_cast<float>(camera_x) + subpixel_x;
			m_pending.camera_fy = static_cast<float>(camera_y) + subpixel_y;
			m_pending.moving = moving;
			m_pending.progress = progress;
			m_pending.offset_x = offset_x;
			m_pending.offset_y = offset_y;
		}

		/// <summary>Records the tracked entity's tile and slide as the frame draws them.</summary>
		/// <tags>remote motion, stop-and-go</tags>
		void note_tracked(int tile_x, int tile_y, bool moving, float progress, float offset_x, float offset_y,
			std::int8_t action, std::int8_t anim_frame)
		{
			if (!m_armed)
			{
				return;
			}
			m_pending.tracked_found = true;
			m_pending.tracked_tile_x = tile_x;
			m_pending.tracked_tile_y = tile_y;
			m_pending.tracked_moving = moving;
			m_pending.tracked_progress = progress;
			m_pending.tracked_offset_x = offset_x;
			m_pending.tracked_offset_y = offset_y;
			m_pending.tracked_action = action;
			m_pending.tracked_anim_frame = anim_frame;
		}

		void note_draw_objects(double ms)
		{
			if (m_armed)
			{
				m_pending.draw_objects_ms += ms;
			}
		}

		void note_background(double ms, std::uint64_t draws)
		{
			if (m_armed)
			{
				m_pending.background_ms += ms;
				m_pending.background_draws += static_cast<std::uint32_t>(draws);
			}
		}

		void begin_render()
		{
			if (m_armed)
			{
				m_render_start = clock::now();
			}
		}

		void before_present()
		{
			if (m_armed)
			{
				m_present_start = clock::now();
			}
		}

		/// <summary>Commits the drawn frame; present_ms and the texture totals come from the renderer after its present.</summary>
		/// <tags>frame pacing</tags>
		void after_present(double present_ms, std::uint64_t texture_loads, double texture_ms, double pacing_spin_ms,
			std::uint64_t resident_gpu_bytes, std::uint64_t resident_cpu_bytes)
		{
			if (!m_armed)
			{
				return;
			}
			const clock::time_point now = clock::now();
			frame_sample sample = m_pending;
			sample.frame = m_next_frame++;
			sample.at_ms = ms_between(m_armed_at, now);
			sample.present_ms = present_ms;
			sample.work_ms = ms_between(m_render_start, m_present_start);
			sample.present_call_ms = ms_between(m_present_start, now);
			sample.texture_loads = static_cast<std::uint32_t>(texture_loads - m_texture_loads);
			sample.texture_ms = texture_ms - m_texture_ms;
			sample.resident_gpu_bytes = resident_gpu_bytes;
			sample.resident_cpu_bytes = resident_cpu_bytes;
			m_texture_loads = texture_loads;
			m_texture_ms = texture_ms;
			sample.pacing_spin_ms = pacing_spin_ms - m_pacing_spin_ms;
			m_pacing_spin_ms = pacing_spin_ms;
			if (sample.in_world)
			{
				if (m_has_last_camera)
				{
					sample.camera_dx = sample.camera_x - m_last_camera_x;
					sample.camera_dy = sample.camera_y - m_last_camera_y;
					sample.camera_fdx = sample.camera_fx - m_last_camera_fx;
					sample.camera_fdy = sample.camera_fy - m_last_camera_fy;
				}
				m_last_camera_x = sample.camera_x;
				m_last_camera_y = sample.camera_y;
				m_last_camera_fx = sample.camera_fx;
				m_last_camera_fy = sample.camera_fy;
				m_has_last_camera = true;
			}

			m_ring[m_head] = sample;
			m_head = (m_head + 1) % m_ring.size();
			m_count = std::min(m_count + 1, m_ring.size());
			m_pending = {};
		}

		/// <summary>The held samples, oldest first.</summary>
		std::vector<frame_sample> samples() const
		{
			std::vector<frame_sample> out;
			out.reserve(m_count);
			const std::size_t size = m_ring.size();
			for (std::size_t i = 0; i < m_count; ++i)
			{
				out.push_back(m_ring[(m_head + size - m_count + i) % size]);
			}
			return out;
		}

	private:
		using clock = std::chrono::steady_clock;

		static double ms_between(clock::time_point from, clock::time_point to)
		{
			return std::chrono::duration<double, std::milli>(to - from).count();
		}

		bool m_armed = false;
		std::uint16_t m_tracked_id = 0;
		std::vector<frame_sample> m_ring;
		std::size_t m_head = 0;
		std::size_t m_count = 0;
		std::uint64_t m_next_frame = 0;
		frame_sample m_pending;
		clock::time_point m_armed_at{};
		clock::time_point m_render_start{};
		clock::time_point m_present_start{};
		std::uint64_t m_texture_loads = 0;
		double m_texture_ms = 0.0;
		double m_pacing_spin_ms = 0.0;
		bool m_has_last_camera = false;
		int m_last_camera_x = 0;
		int m_last_camera_y = 0;
		float m_last_camera_fx = 0.0f;
		float m_last_camera_fy = 0.0f;
	};
}

#endif
