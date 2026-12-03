#pragma once

// display_clock.h: the time a world frame draws its motion at (HH-0140 G3 S2).
//
// The game time read at the start of an update lands a varying work time before the frame reaches the screen, so
// motion sampled with it is uneven against what the eye sees (measured 77-126% per-frame speed at 60 Hz). Each frame
// draws at one instant, taken once (HH-0239):
// - Under the engine's frame cap the instant is the frame's scheduled start (IRenderer::get_frame_pacing()
//   .frame_age_ms): the cap's absolute deadline grid while frames fit, so they step by exactly one period; the
//   overrun's end when one did not, so a slow frame draws at its real time.
// - Unpaced, a frame is shown as soon as it is drawn, so it draws at its render start.
// - When the display paces (vsync) frames reach the screen one refresh apart, so the clock steps by whole periods (a
//   dropped frame counts as two) and drifts slowly toward the real render start. That grid holds only while the
//   smoothed render interval sits near a whole number of periods: a client slower than its period (19 ms frames at
//   60 Hz) or a wrong monitor rate would otherwise lag the render start and catch up with a double step every few
//   frames, so it draws at the render start too. (Under the engine's cap that stepping lagged up to 9 ms when work
//   straddled the period, measured at cap 100; the deadline grid needs no smoothing.)
// The time never goes back: a frame that would draw earlier than the last one holds it instead, since an earlier time
// slides entities backwards. The result is in GameClock milliseconds with a fraction, for EntityMotion::update.
#include <algorithm>
#include <cmath>
#include <cstdint>

#include "common_types.h"
#include "renderer.h"

namespace hb::client
{
	struct frame_time
	{
		uint32_t ms = 0;        // GameClock milliseconds
		float fraction = 0.0f;  // and the part of the next one, [0, 1)
	};

	class display_clock
	{
	public:
		/// <summary>Returns the instant to draw this frame's motion at; call once per frame with the renderer's
		/// pacing for it. The result never goes back, and follows the pacing rules in the file header.</summary>
		/// <tags>frame pacing, motion, vsync, frame cap</tags>
		frame_time next(const hb::shared::render::frame_pacing& pacing)
		{
			const double period_ms = pacing.period_ms;
			const double now = GameClock::get_time_ms_precise();
			const double previous = m_display;
			m_interval = m_started ? m_interval + (now - m_last_render - m_interval) * interval_follow : period_ms;
			if (!pacing.display_paced)
			{
				const double instant = period_ms > 0.0 ? now - pacing.frame_age_ms : now;
				m_display = m_started ? std::max(instant, previous) : instant;
			}
			else if (m_started && locked(period_ms))
			{
				const double frames = std::max(1.0, std::round((now - m_last_render) / period_ms));
				m_display += frames * period_ms;
				const double error = now - m_display;
				m_display = std::abs(error) > period_ms ? std::max(now, previous) : m_display + error * phase_follow;
			}
			else
			{
				m_display = m_started ? std::max(now, previous) : now;
			}
			m_started = true;
			m_last_render = now;
			const double whole = std::floor(m_display);
			return { static_cast<uint32_t>(static_cast<int64_t>(whole)), std::min(static_cast<float>(m_display - whole), max_fraction) };
		}

	private:
		static constexpr double phase_follow = 0.1;     // share of the drift from the render start corrected per frame
		static constexpr double interval_follow = 0.1;  // smoothing of the measured render interval
		static constexpr double lock_tolerance = 0.1;   // how far from a whole number of periods still counts as paced
		static constexpr float max_fraction = 0.99999994f;  // the largest float below 1: the cast must not round up to 1

		/// <summary>True when frames arrive on the present grid: the display is paced and the smoothed render
		/// interval is close to a whole number of periods.</summary>
		/// <tags>frame pacing, vsync, refresh period</tags>
		bool locked(double period_ms) const
		{
			if (period_ms <= 0.0)
			{
				return false;
			}
			const double periods = m_interval / period_ms;
			return periods >= 0.5 && std::abs(periods - std::round(periods)) < lock_tolerance;
		}

		bool m_started = false;
		double m_display = 0.0;
		double m_last_render = 0.0;
		double m_interval = 0.0;
	};
}
