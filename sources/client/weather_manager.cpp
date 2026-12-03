// map_data.h must come before weather_manager.h — it pulls in global_def.h which
// sets GLOBALDEF_H_RESOLUTION_FUNCTIONS, preventing render_constants.h from
// redefining LOGICAL_WIDTH/HEIGHT when renderer.h is included below.
#include "map_data.h"
#include "weather_manager.h"
#include "renderer.h"
#include "sprite_collection.h"
#include "camera.h"
#include "audio_manager.h"
#include "common_types.h"
#include "effect_sprites.h"
#include "texture.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <random>
#include <vector>

/// <summary>Procedural lightning, ported from Helbreath-SDL's bolt_geometry (HH-0618 G5, d-142: "a more realistic
/// version"): a midpoint-displaced channel drawn as soft additive quads, a wide glow pass then a narrow core.</summary>
/// <tags>lightning, bolt, procedural, additive</tags>
namespace hb::client::lightning
{
	struct point
	{
		double x = 0.0, y = 0.0;
	};

	/// <summary>How a channel is lit; the widths and glow are SDL's Lightning spells' own. The core is drawn struck (white
	/// hot and wider), the glow keeps its blue.</summary>
	struct style
	{
		double core_width = 2.0;   // px of the bright core
		double glow_width = 11.0;  // px of the soft outer glow
		hb::shared::render::Color glow{90, 90, 220};
		double alpha = 1.0;
	};

	constexpr int strip_size = 16;              // the strip's own size; it is stretched far past this
	constexpr double glow_pass_alpha = 0.45;    // the wide pass against the core's full strength
	constexpr double min_visible_pass = 0.004;  // a pass dimmer than this adds under one 8-bit step
	constexpr double lit_width_gain = 1.5;      // a struck channel burns wider...
	constexpr hb::shared::render::Color lit_color{255, 255, 255};   // ...and white hot

	/// <summary>One spell's bolt shape, Helbreath-SDL's beam values: 2^splits segments, the first midpoint straying up to
	/// wander px (the world is 1:1 on screen, as in SDL's view), each finer level keeping roughness of it, and forks
	/// branches peeling off the channel.</summary>
	struct shape_spec
	{
		int splits;
		double wander;
		double roughness;
		int forks;
	};
	constexpr shape_spec lightning_shape{6, 40.0, 0.68, 3};
	constexpr shape_spec lightning_bolt_shape{5, 22.0, 0.62, 2};

	constexpr double fork_alpha = 0.6;        // a branch is dimmer than the main channel
	constexpr double fork_reach = 0.45;       // how far down the remaining drop a branch gets
	constexpr double fork_spread = 60.0;      // px a branch may stray sideways from straight down
	constexpr int fork_split_reduction = 2;   // a branch is two subdivision levels coarser...
	constexpr double fork_wander_scale = 0.5; // ...and strays half as far

	/// <summary>One bloom pass: its px width and its alpha against the core's full strength.</summary>
	struct bloom_pass
	{
		double width;
		double alpha;
	};
	constexpr bloom_pass bloom_passes[]{{64.0, 0.07}, {30.0, 0.14}};
	constexpr hb::shared::render::Color bloom_color{175, 150, 255};
	constexpr double fork_bloom_scale = 0.5;   // a branch's bloom, applied on top of the fork's own 0.6 alpha (effective 0.3)

	/// <summary>A channel's points, from its start to its end.</summary>
	using path = std::vector<point>;

	/// <summary>The unit perpendicular of a segment (screen y down) and its length; a zero normal when degenerate.</summary>
	static double segment_normal(const point& a, const point& b, double& normal_x, double& normal_y)
	{
		const double dx = b.x - a.x;
		const double dy = b.y - a.y;
		const double length = std::sqrt(dx * dx + dy * dy);
		normal_x = length > 0.0 ? -dy / length : 0.0;
		normal_y = length > 0.0 ? dx / length : 0.0;
		return length;
	}

	/// <summary>Midpoint displacement from a to b: 2^splits + 1 points, a first, each level's midpoints pushed along their
	/// segment's perpendicular so the channel wanders without doubling back.</summary>
	static void build_path(path& out, point a, point b, int splits, double wander, double roughness, std::mt19937& rng)
	{
		const std::size_t last = std::size_t{1} << std::clamp(splits, 1, 7);
		out.assign(last + 1, a);
		out[last] = b;
		std::uniform_real_distribution<double> sway(-1.0, 1.0);
		double amount = wander;
		for (std::size_t step = last; step > 1; step /= 2)
		{
			for (std::size_t i = 0; i < last; i += step)
			{
				const point& p0 = out[i];
				const point& p1 = out[i + step];
				double nx = 0.0;
				double ny = 0.0;
				segment_normal(p0, p1, nx, ny);
				const double push = sway(rng) * amount;
				out[i + step / 2] = {(p0.x + p1.x) * 0.5 + nx * push, (p0.y + p1.y) * 0.5 + ny * push};
			}
			amount *= roughness;
		}
	}

	/// <summary>The strip's pixels: white, its alpha falling off squared from the centre row to both edges.</summary>
	static hb::shared::render::image_pixels strip_pixels()
	{
		hb::shared::render::image_pixels pixels{strip_size, strip_size, std::vector<uint8_t>(strip_size * strip_size * 4, 255)};
		const double centre = (strip_size - 1) / 2.0;
		for (int y = 0; y < strip_size; ++y)
		{
			const double d = (std::min)(1.0, std::abs(y - centre) / centre);
			const auto alpha = static_cast<uint8_t>((1.0 - d) * (1.0 - d) * 255.0 + 0.5);
			for (int x = 0; x < strip_size; ++x)
				pixels.rgba[static_cast<std::size_t>((y * strip_size + x) * 4 + 3)] = alpha;
		}
		return pixels;
	}

	/// <summary>One additive pass along a channel: each segment a quad of the strip, half_width px to each side.</summary>
	static void draw_strip_pass(hb::shared::render::IRenderer& renderer, hb::shared::render::ITexture& strip,
	                            const path& channel, double half_width, hb::shared::render::Color tint)
	{
		for (std::size_t i = 0; i + 1 < channel.size(); ++i)
		{
			double nx = 0.0;
			double ny = 0.0;
			if (segment_normal(channel[i], channel[i + 1], nx, ny) <= 0.0)
				continue;
			nx *= half_width;
			ny *= half_width;
			const point& p0 = channel[i];
			const point& p1 = channel[i + 1];
			const std::array<float, 4> xs{static_cast<float>(p0.x - nx), static_cast<float>(p1.x - nx),
			                              static_cast<float>(p1.x + nx), static_cast<float>(p0.x + nx)};
			const std::array<float, 4> ys{static_cast<float>(p0.y - ny), static_cast<float>(p1.y - ny),
			                              static_cast<float>(p1.y + ny), static_cast<float>(p0.y + ny)};
			renderer.draw_texture_quad(&strip, 0.0f, 0.0f, static_cast<float>(strip_size), static_cast<float>(strip_size),
			                           xs, ys, {tint, hb::shared::render::BlendMode::Additive});
		}
	}

	/// <summary>A fake bloom: wide, soft, low-alpha violet-white passes under the glow, hugging the path. The strip's
	/// squared falloff makes each pass strongest on the path and fading out to its edge; scale weakens a fork's.</summary>
	static void draw_bloom(hb::shared::render::IRenderer& renderer, hb::shared::render::ITexture& strip,
	                       const path& channel, double scale)
	{
		for (const bloom_pass& pass : bloom_passes)
		{
			const double a = pass.alpha * scale;
			if (a <= min_visible_pass)
				continue;
			hb::shared::render::Color tint = bloom_color;
			tint.a = static_cast<uint8_t>(std::clamp(a, 0.0, 1.0) * 255.0);
			draw_strip_pass(renderer, strip, channel, pass.width * 0.5, tint);
		}
	}

	/// <summary>Every segment as one additive quad of the strip, the glow pass first, then the core.</summary>
	static void draw_path(hb::shared::render::IRenderer& renderer, hb::shared::render::ITexture& strip,
	                      const path& channel, const style& look)
	{
		for (const bool core : {false, true})
		{
			const double a = look.alpha * (core ? 1.0 : glow_pass_alpha);
			if (a <= min_visible_pass)
				continue;
			const double half_width = (core ? look.core_width : look.glow_width) * lit_width_gain * 0.5;
			hb::shared::render::Color tint = core ? lit_color : look.glow;
			tint.a = static_cast<uint8_t>(std::clamp(a, 0.0, 1.0) * 255.0);
			draw_strip_pass(renderer, strip, channel, half_width, tint);
		}
	}
}

weather_manager& weather_manager::get()
{
	static weather_manager instance;
	return instance;
}

weather_manager::~weather_manager() = default;

void weather_manager::initialize()
{
	m_is_active = false;
	m_effect_type = 0;
	m_weather_status = 0;
	m_last_update_time = 0;
	m_is_xmas = false;
	m_ambient_light_level = 1;
	reset_particles();
}

void weather_manager::shutdown()
{
	m_bolt_strip.reset();   // while the renderer that made it is still there
	m_renderer = nullptr;
	m_effect_sprites = nullptr;
	m_camera = nullptr;
	m_map_data = nullptr;
}

void weather_manager::set_dependencies(hb::shared::render::IRenderer& renderer,
                                     hb::shared::sprite::SpriteCollection& effect_sprites,
                                     CCamera& camera)
{
	m_renderer = &renderer;
	m_effect_sprites = &effect_sprites;
	m_camera = &camera;
}

void weather_manager::set_map_data(CMapData* map_data)
{
	m_map_data = map_data;
}

void weather_manager::reset_particles()
{
	for (auto& p : m_particles)
	{
		p.x = 0;
		p.bx = 0;
		p.y = 0;
		p.step = 0;
	}
}

/// <summary>The particles in use: a fifth for light rain or snow, half for medium, all for heavy.</summary>
short weather_manager::active_particle_count() const
{
	switch (m_effect_type) {
	case 1:
	case 4: return game_limits::max_weather_objects / 5;
	case 2:
	case 5: return game_limits::max_weather_objects / 2;
	default: return game_limits::max_weather_objects;
	}
}

void weather_manager::draw_rain()
{
	int i;
	short dX, dY, cnt = active_particle_count();
	char temp_frame;

	for (i = 0; i < cnt; i++)
	{
		if ((m_particles[i].step >= 0) && (m_particles[i].step < 20) && (m_particles[i].x != 0))
		{
			dX = m_particles[i].x - m_camera->get_x();
			dY = m_particles[i].y - m_camera->get_y();
			temp_frame = m_particles[i].step / 6;
			(*m_effect_sprites)[hb::client::effect_sprite::particle_rain_drop]->draw(dX, dY, temp_frame, hb::shared::sprite::DrawParams::additive_no_color_key());
		}
		else if ((m_particles[i].step >= 20) && (m_particles[i].step < 25) && (m_particles[i].x != 0))
		{
			dX = m_particles[i].x - m_camera->get_x();
			dY = m_particles[i].y - m_camera->get_y();
			(*m_effect_sprites)[hb::client::effect_sprite::particle_rain_splash]->draw(dX, dY, m_particles[i].step - 20, hb::shared::sprite::DrawParams::additive_no_color_key());
		}
	}
}

void weather_manager::draw_snow()
{
	constexpr int MaxSnowAccum = 1000;
	static int ix1[MaxSnowAccum];
	static int iy2[MaxSnowAccum];
	static int frame[MaxSnowAccum];
	int i;
	short dX, dY, cnt = active_particle_count();
	char temp_frame;

	for (i = 0; i < cnt; i++)
	{
		if ((m_particles[i].step >= 0) && (m_particles[i].step < 80))
		{
			dX = m_particles[i].x - m_camera->get_x();
			dY = m_particles[i].y - m_camera->get_y();

			// Snow on the lower bar
			if (dY >= LOGICAL_HEIGHT() - 20)
			{
				temp_frame = (m_particles[i].step / 20) * 3;
				dX = m_particles[i].bx;
				dY = LOGICAL_HEIGHT() - 54;
			}
			else temp_frame = (m_particles[i].step / 20) * 3 + (rand() % 3);

			(*m_effect_sprites)[hb::client::effect_sprite::particle_snow]->draw(dX, dY, temp_frame, hb::shared::sprite::DrawParams::additive_no_color_key());

			if (m_is_xmas == true)
			{
				if (dY == LOGICAL_HEIGHT() - 55)
				{
					ix1[m_xmas_snow_count] = dX;
					iy2[m_xmas_snow_count] = dY + (rand() % 5);
					frame[m_xmas_snow_count] = temp_frame;
					m_xmas_snow_count++;
				}
				if (m_xmas_snow_count >= MaxSnowAccum) m_xmas_snow_count = 0;
			}
		}
	}
	if (m_is_xmas == true)
	{
		for (i = 0; i < MaxSnowAccum; i++)
		{
			if (iy2[i] > 10) (*m_effect_sprites)[hb::client::effect_sprite::particle_snow]->draw(ix1[i], iy2[i], frame[i], hb::shared::sprite::DrawParams::additive_no_color_key());
		}
	}
}

void weather_manager::draw()
{
	if (!m_effect_sprites || !m_camera) return;

	switch (m_effect_type) {
	case 1:
	case 2:
	case 3: draw_rain(); break;
	case 4:
	case 5:
	case 6: draw_snow(); break;
	}
}

void weather_manager::update_rain()
{
	int i;
	short cnt = active_particle_count();
	char  add;

	for (i = 0; i < cnt; i++)
	{
		m_particles[i].step++;
		if ((m_particles[i].step >= 0) && (m_particles[i].step < 20))
		{
			add = (40 - m_particles[i].step);
			if (add < 0) add = 0;
			m_particles[i].y = m_particles[i].y + add;
			if (add != 0)
				m_particles[i].x = m_particles[i].x - 1;
		}
		else if (m_particles[i].step >= 25)
		{
			if (m_is_active == false)
			{
				m_particles[i].x = 0;
				m_particles[i].y = 0;
				m_particles[i].step = 30;
			}
			else
			{
				m_particles[i].x = (m_map_data->m_pivot_x * 32) + ((rand() % 940) - 200) + 300;
				m_particles[i].y = (m_map_data->m_pivot_y * 32) + ((rand() % LOGICAL_WIDTH()) - LOGICAL_HEIGHT()) + 240;
				m_particles[i].step = -1 * (rand() % 10);
			}
		}
	}
}

void weather_manager::update_snow()
{
	int i;
	short cnt = active_particle_count();
	char  add;

	for (i = 0; i < cnt; i++)
	{
		m_particles[i].step++;
		if ((m_particles[i].step >= 0) && (m_particles[i].step < 80))
		{
			add = (80 - m_particles[i].step) / 10;
			if (add < 0) add = 0;
			m_particles[i].y = m_particles[i].y + add;

			// Snow on the lower bar
			if (m_particles[i].y > (LOGICAL_HEIGHT() - 54 + m_camera->get_y()))
			{
				m_particles[i].y = LOGICAL_HEIGHT() - 10 + m_camera->get_y();
				if ((rand() % 10) != 2) m_particles[i].step--;
				if (m_particles[i].bx == 0) m_particles[i].bx = m_particles[i].x - m_camera->get_x();

			}
			else m_particles[i].x += 1 - (rand() % 3);
		}
		else if (m_particles[i].step >= 80)
		{
			if (m_is_active == false)
			{
				m_particles[i].x = 0;
				m_particles[i].y = 0;
				m_particles[i].bx = 0;
				m_particles[i].step = 80;
			}
			else
			{
				m_particles[i].x = (m_map_data->m_pivot_x * 32) + ((rand() % 940) - 200) + 300;
				m_particles[i].y = (m_map_data->m_pivot_y * 32) + ((rand() % LOGICAL_WIDTH()) - LOGICAL_HEIGHT()) + LOGICAL_HEIGHT();
				m_particles[i].step = -1 * (rand() % 10);
				m_particles[i].bx = 0;
			}
		}
	}
}

void weather_manager::update(uint32_t current_time)
{
	if (!m_map_data || !m_camera) return;

	if ((current_time - m_last_update_time) < 30) return;
	m_last_update_time = current_time;

	switch (m_effect_type) {
	case 1:
	case 2:
	case 3: update_rain(); break;
	case 4:
	case 5:
	case 6: update_snow(); break;
	}
}

void weather_manager::set_ambient_light(char level)
{
	m_ambient_light_level = level;
	if (m_renderer)
		m_renderer->set_ambient_light_level(level);
}

void weather_manager::set_weather(bool start, char effect_type)
{
	audio_manager::get().stop_sound(sound_type::effect, 38);

	if (start == true)
	{
		m_is_active = true;
		m_effect_type = effect_type;

		if (audio_manager::get().is_sound_enabled() && (effect_type >= 1) && (effect_type <= 3))
			audio_manager::get().play_sound_loop(sound_type::effect, 38);

		for (auto& p : m_particles)
		{
			p.x = 1;
			p.bx = 1;
			p.y = 1;
			p.step = -1 * (rand() % 40);
		}
	}
	else
	{
		m_is_active = false;
		m_effect_type = 0;
	}

	// reset Xmas snow accumulation state so stale data doesn't persist across weather changes
	m_xmas_snow_count = 0;
}

void weather_manager::reset_session()
{
	set_weather(false, 0);
	m_weather_status = 0;
	m_is_xmas = false;
	reset_particles();
}

hb::shared::render::ITexture* weather_manager::bolt_strip()
{
	if (!m_bolt_strip && m_renderer)
		m_bolt_strip.reset(m_renderer->create_texture_from_rgba(hb::client::lightning::strip_pixels()));
	return m_bolt_strip.get();
}

void weather_manager::draw_thunder_effect(int sX, int sY, int dX, int dY, int rX, int rY, char type, std::uint32_t shape_seed, bolt_kind::type kind)
{
	if (!m_renderer || !m_effect_sprites) return;
	hb::shared::render::ITexture* strip = bolt_strip();
	if (!strip) return;

	namespace lightning = hb::client::lightning;
	// The shape comes from the caller's stable seed and the effect's own wobble (rX, rY), never the screen ends, so a
	// strike keeps it while the camera scrolls or a bolt travels; each strand of a bundle (rX differs) takes its own
	std::seed_seq seed{shape_seed, static_cast<std::uint32_t>(rX), static_cast<std::uint32_t>(rY), static_cast<std::uint32_t>(type)};
	std::mt19937 rng(seed);
	const lightning::shape_spec& shape = kind == bolt_kind::lightning ? lightning::lightning_shape : lightning::lightning_bolt_shape;
	const lightning::point from{static_cast<double>(sX), static_cast<double>(sY)};
	const lightning::point to{static_cast<double>(dX), static_cast<double>(dY)};
	// kept across calls so a per-frame effect does not allocate
	thread_local lightning::path path;
	thread_local lightning::path branch;
	lightning::build_path(path, from, to, shape.splits, shape.wander, shape.roughness, rng);

	// Type 1 is the main channel; type 2 a thin strand beside it, at half strength as the original drew it
	lightning::style look;
	if (type == 2)
	{
		look.core_width = 1.0;
		look.glow_width = 5.0;
		look.alpha = 0.5;
	}
	if (type == 1)
		lightning::draw_bloom(*m_renderer, *strip, path, look.alpha);
	lightning::draw_path(*m_renderer, *strip, path, look);

	// Branches peel off the main channel's interior points and die short of the ground, from the same rng in SDL's order
	if (type == 1 && path.size() > 2)
	{
		std::uniform_real_distribution<double> unit01(0.0, 1.0);
		lightning::style fork_look = look;
		fork_look.alpha *= lightning::fork_alpha;
		for (int f = 0; f < shape.forks; ++f)
		{
			const std::size_t at = static_cast<std::size_t>(unit01(rng) * static_cast<double>(path.size() - 2)) + 1;
			const lightning::point root = path[at];
			const double spread = (unit01(rng) * 2.0 - 1.0) * lightning::fork_spread;
			const lightning::point tip{root.x + (to.x - root.x) * lightning::fork_reach + spread,
			                           root.y + (to.y - root.y) * lightning::fork_reach};
			lightning::build_path(branch, root, tip, shape.splits - lightning::fork_split_reduction,
			                      shape.wander * lightning::fork_wander_scale, shape.roughness, rng);
			lightning::draw_bloom(*m_renderer, *strip, branch, fork_look.alpha * lightning::fork_bloom_scale);
			lightning::draw_path(*m_renderer, *strip, branch, fork_look);
		}
	}

	if (type == 1)
		(*m_effect_sprites)[hb::client::effect_sprite::lightning_strand]->draw(dX, dY, (rand() % 2), hb::shared::sprite::DrawParams::alpha_blend(0.75f));
}
