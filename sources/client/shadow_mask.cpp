#include "shadow_mask.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>

namespace hb::client
{

/// <summary>Sub-pixels per pixel along each axis where the reference draws shapes (PIL at 4x, then a box filter).</summary>
constexpr int supersample = 4;
/// <summary>Sub-pixels of 16 a shadow pixel needs: the reference's box mean >= 110 (shapes) or >= 100 (grounded) of 255
/// both come to 7.</summary>
constexpr int coverage_threshold = 7;
/// <summary>A log's drawn width against its listed width: 0.85 for frames, 0.8 for parts (reference values).</summary>
constexpr float frame_log_scale = 0.85f;
constexpr float parts_log_scale = 0.8f;
/// <summary>Half the outline drawn round an upright face: the reference's 6 sub-pixel line.</summary>
constexpr float face_outline_half = 0.75f;
/// <summary>Steps along a round body, each one ellipse (reference: 81 points).</summary>
constexpr int round_steps = 80;
/// <summary>Margin round the picture where shape shadows may fall, beyond the leftward lean of its own height.</summary>
constexpr int shape_margin = 64;
/// <summary>Deck: the canvas reference pads the picture by, its erosion half width and its median half window.</summary>
constexpr int deck_pad = 120;
constexpr int deck_extra = 150;
constexpr int deck_bar_half = 12;
constexpr int deck_median_half = 15;

/// <summary>A shape point's place on the ground: x - (g - y), g - (g - y) / 3 (the reference projection).</summary>
struct ground_point
{
	float x = 0.0f;
	float y = 0.0f;
};

static ground_point project(float x, float y, float g)
{
	return ground_point{x - (g - y), g - (g - y) / 3.0f};
}

/// <summary>The smallest mask holding every set bit of a grid whose cell (0, 0) lies at (origin_x, origin_y).</summary>
static shadow_mask crop(const std::vector<std::uint8_t>& bits, int width, int height, int origin_x, int origin_y)
{
	int left = width;
	int top = height;
	int right = -1;
	int bottom = -1;
	for (int y = 0; y < height; y++)
	{
		for (int x = 0; x < width; x++)
		{
			if (bits[y * width + x] == 0)
				continue;
			left = std::min(left, x);
			right = std::max(right, x);
			top = std::min(top, y);
			bottom = std::max(bottom, y);
		}
	}
	shadow_mask mask;
	if (right < 0)
		return mask;
	mask.x = origin_x + left;
	mask.y = origin_y + top;
	mask.width = right - left + 1;
	mask.height = bottom - top + 1;
	mask.bits.resize(static_cast<std::size_t>(mask.width) * mask.height);
	for (int y = 0; y < mask.height; y++)
		std::copy_n(bits.begin() + (top + y) * width + left, mask.width, mask.bits.begin() + y * mask.width);
	return mask;
}

/// <summary>Both masks' pixels in one.</summary>
static shadow_mask merge(const shadow_mask& a, const shadow_mask& b)
{
	if (a.width == 0)
		return b;
	if (b.width == 0)
		return a;
	const int left = std::min(a.x, b.x);
	const int top = std::min(a.y, b.y);
	const int width = std::max(a.x + a.width, b.x + b.width) - left;
	const int height = std::max(a.y + a.height, b.y + b.height) - top;
	std::vector<std::uint8_t> bits(static_cast<std::size_t>(width) * height, 0);
	for (const shadow_mask* part : {&a, &b})
	{
		for (int y = 0; y < part->height; y++)
		{
			for (int x = 0; x < part->width; x++)
			{
				if (part->bits[y * part->width + x] != 0)
					bits[(part->y - top + y) * width + part->x - left + x] = 1;
			}
		}
	}
	return crop(bits, width, height, left, top);
}

/// <summary>Shapes drawn at 4x and resolved by coverage, as the reference draws them with PIL. Shapes take picture pixel
/// coordinates: a point at pixel p lies at the centre of that pixel.</summary>
class coverage_canvas
{
public:
	coverage_canvas(int origin_x, int origin_y, int width, int height)
		: m_origin_x(origin_x), m_origin_y(origin_y), m_width(width), m_height(height),
		  m_cells(static_cast<std::size_t>(width) * supersample * height * supersample, 0)
	{
	}

	/// <summary>A log: a band of half width line_half between the points with round ends of radius cap.</summary>
	void log(ground_point a, ground_point b, float line_half, float cap)
	{
		band(a, b, line_half);
		disc(a, cap, cap);
		disc(b, cap, cap);
	}

	/// <summary>A filled polygon with its outline.</summary>
	void polygon(const std::vector<ground_point>& points)
	{
		if (points.size() < 3)
			return;
		float min_x = points[0].x, max_x = points[0].x, min_y = points[0].y, max_y = points[0].y;
		for (const ground_point& p : points)
		{
			min_x = std::min(min_x, p.x);
			max_x = std::max(max_x, p.x);
			min_y = std::min(min_y, p.y);
			max_y = std::max(max_y, p.y);
		}
		fill(min_x, min_y, max_x, max_y, [&points](float x, float y)
		{
			bool inside = false;
			for (std::size_t i = 0, j = points.size() - 1; i < points.size(); j = i++)
			{
				const ground_point& a = points[i];
				const ground_point& b = points[j];
				if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x)
					inside = !inside;
			}
			return inside;
		});
		for (std::size_t i = 0; i < points.size(); i++)
			band(points[i], points[(i + 1) % points.size()], face_outline_half);
	}

	/// <summary>An ellipse of half axes rx, ry.</summary>
	void disc(ground_point c, float rx, float ry)
	{
		if (rx <= 0.0f || ry <= 0.0f)
			return;
		fill(c.x - rx, c.y - ry, c.x + rx, c.y + ry, [c, rx, ry](float x, float y)
		{
			const float dx = (x - c.x) / rx;
			const float dy = (y - c.y) / ry;
			return dx * dx + dy * dy <= 1.0f;
		});
	}

	shadow_mask resolve() const
	{
		std::vector<std::uint8_t> bits(static_cast<std::size_t>(m_width) * m_height, 0);
		const int row_cells = m_width * supersample;
		for (int y = 0; y < m_height; y++)
		{
			for (int x = 0; x < m_width; x++)
			{
				int count = 0;
				for (int sy = 0; sy < supersample; sy++)
				{
					const std::uint8_t* row = &m_cells[(y * supersample + sy) * row_cells + x * supersample];
					for (int sx = 0; sx < supersample; sx++)
						count += row[sx];
				}
				bits[y * m_width + x] = count >= coverage_threshold ? 1 : 0;
			}
		}
		return crop(bits, m_width, m_height, m_origin_x, m_origin_y);
	}

private:
	/// <summary>A band of half width half round the segment, no ends.</summary>
	void band(ground_point a, ground_point b, float half)
	{
		const float dx = b.x - a.x;
		const float dy = b.y - a.y;
		const float length_sq = dx * dx + dy * dy;
		if (length_sq <= 0.0f || half <= 0.0f)
			return;
		fill(std::min(a.x, b.x) - half, std::min(a.y, b.y) - half, std::max(a.x, b.x) + half, std::max(a.y, b.y) + half,
			[a, dx, dy, length_sq, half](float x, float y)
			{
				const float t = ((x - a.x) * dx + (y - a.y) * dy) / length_sq;
				if (t < 0.0f || t > 1.0f)
					return false;
				const float px = a.x + t * dx - x;
				const float py = a.y + t * dy - y;
				return px * px + py * py <= half * half;
			});
	}

	/// <summary>Sets every sub-pixel in the box (picture pixel coordinates) whose centre inside(x, y) accepts.</summary>
	template <typename inside_test>
	void fill(float min_x, float min_y, float max_x, float max_y, const inside_test& inside)
	{
		const int cols = m_width * supersample;
		const int rows = m_height * supersample;
		// Picture pixel p is the canvas span [p - origin, p - origin + 1); a shape point at p sits at its centre
		const auto to_cell = [](float picture, int origin) { return (picture - static_cast<float>(origin) + 0.5f) * supersample; };
		const int first_col = std::max(0, static_cast<int>(std::floor(to_cell(min_x, m_origin_x))) - 1);
		const int last_col = std::min(cols - 1, static_cast<int>(std::ceil(to_cell(max_x, m_origin_x))) + 1);
		const int first_row = std::max(0, static_cast<int>(std::floor(to_cell(min_y, m_origin_y))) - 1);
		const int last_row = std::min(rows - 1, static_cast<int>(std::ceil(to_cell(max_y, m_origin_y))) + 1);
		for (int row = first_row; row <= last_row; row++)
		{
			const float y = (static_cast<float>(row) + 0.5f) / supersample + static_cast<float>(m_origin_y) - 0.5f;
			for (int col = first_col; col <= last_col; col++)
			{
				const float x = (static_cast<float>(col) + 0.5f) / supersample + static_cast<float>(m_origin_x) - 0.5f;
				if (inside(x, y))
					m_cells[static_cast<std::size_t>(row) * cols + col] = 1;
			}
		}
	}

	int m_origin_x;
	int m_origin_y;
	int m_width;
	int m_height;
	std::vector<std::uint8_t> m_cells;
};

/// <summary>Grounded shadow (the reference's solid_mask): each column stands on its lowest drawn pixel, the ground line
/// rising no faster than slope per column, and every drawn pixel at first_row or below is laid down from there.</summary>
static shadow_mask ground_mask(const picture_alpha& picture, float slope, int first_row)
{
	const int w = picture.width;
	const int h = picture.height;
	const int pad = h;
	std::vector<double> base(w, 0.0);
	for (int x = 0; x < w; x++)
	{
		for (int y = h - 1; y >= std::max(0, first_row); y--)
		{
			if (picture.at(x, y))
			{
				base[x] = static_cast<double>(y + 1);
				break;
			}
		}
	}
	for (int x = 1; x < w; x++)
		base[x] = std::max(base[x], base[x - 1] - slope);
	for (int x = w - 2; x >= 0; x--)
		base[x] = std::max(base[x], base[x + 1] - slope);

	const int cols = (w + pad + 4) * supersample;
	const int rows = (h + 4) * supersample;
	std::vector<std::uint8_t> cells(static_cast<std::size_t>(cols) * rows, 0);
	for (int y = std::max(0, first_row); y < h; y++)
	{
		for (int x = 0; x < w; x++)
		{
			if (!picture.at(x, y))
				continue;
			for (int sy = 0; sy < supersample; sy++)
			{
				for (int sx = 0; sx < supersample; sx++)
				{
					const double sub_y = (sy + 0.5) / supersample;
					const double sub_x = (sx + 0.5) / supersample;
					const double lift = base[x] - (y + sub_y);
					// Truncated toward zero, as the reference's astype(int)
					const int col = static_cast<int>((x + sub_x - lift + pad) * supersample);
					const int row = static_cast<int>((base[x] - lift / 3.0) * supersample);
					if (col >= 0 && row >= 0 && col < cols && row < rows)
						cells[static_cast<std::size_t>(row) * cols + col] = 1;
				}
			}
		}
	}

	const int out_w = w + pad + 4;
	const int out_h = h + 4;
	std::vector<std::uint8_t> bits(static_cast<std::size_t>(out_w) * out_h, 0);
	for (int y = 0; y < out_h; y++)
	{
		for (int x = 0; x < out_w; x++)
		{
			int count = 0;
			for (int sy = 0; sy < supersample; sy++)
				for (int sx = 0; sx < supersample; sx++)
					count += cells[static_cast<std::size_t>(y * supersample + sy) * cols + x * supersample + sx];
			bits[y * out_w + x] = count >= coverage_threshold ? 1 : 0;
		}
	}
	// Close the one-pixel holes the column steps leave: a 3x3 maximum, then a 3x3 minimum (edges repeated)
	const auto rank3 = [out_w, out_h](const std::vector<std::uint8_t>& from, bool maximum)
	{
		std::vector<std::uint8_t> to(from.size(), 0);
		for (int y = 0; y < out_h; y++)
		{
			for (int x = 0; x < out_w; x++)
			{
				std::uint8_t value = maximum ? 0 : 1;
				for (int dy = -1; dy <= 1; dy++)
				{
					for (int dx = -1; dx <= 1; dx++)
					{
						const std::uint8_t at = from[std::clamp(y + dy, 0, out_h - 1) * out_w + std::clamp(x + dx, 0, out_w - 1)];
						value = maximum ? std::max(value, at) : std::min(value, at);
					}
				}
				to[y * out_w + x] = value;
			}
		}
		return to;
	};
	bits = rank3(rank3(bits, true), false);
	return crop(bits, out_w, out_h, -pad, 0);
}

/// <summary>Tree shadow: the tree's picture with each row height of a shadow row high and moved skew px sideways, its base
/// at offset from the picture's bottom-left corner (pixels sampled at their centres).</summary>
static shadow_mask tree_mask(const picture_alpha& picture, const shadow_spec& spec)
{
	if (spec.height <= 0.0f)
		return {};
	const float h = static_cast<float>(picture.height);
	const float w = static_cast<float>(picture.width);
	const float corner_x = spec.offset_x - spec.skew * h;
	const float corner_y = h + spec.offset_y - spec.height * h;
	const int left = static_cast<int>(std::floor(std::min(corner_x, corner_x + spec.skew * h)));
	const int right = static_cast<int>(std::ceil(std::max(corner_x + w, corner_x + w + spec.skew * h)));
	const int top = static_cast<int>(std::floor(corner_y));
	const int bottom = static_cast<int>(std::ceil(corner_y + spec.height * h));
	const int width = right - left;
	const int height = bottom - top;
	std::vector<std::uint8_t> bits(static_cast<std::size_t>(width) * height, 0);
	for (int row = 0; row < height; row++)
	{
		const float y = (static_cast<float>(top + row) + 0.5f - corner_y) / spec.height;
		const int v = static_cast<int>(std::floor(y));
		if (v < 0 || v >= picture.height)
			continue;
		for (int col = 0; col < width; col++)
		{
			const int u = static_cast<int>(std::floor(static_cast<float>(left + col) + 0.5f - corner_x - spec.skew * y));
			if (picture.at(u, v))
				bits[row * width + col] = 1;
		}
	}
	return crop(bits, width, height, left, top);
}

/// <summary>Logs, faces, round bodies and stones (the reference's frame_mask and post_mask).</summary>
static shadow_mask shape_mask(const picture_alpha& picture, const shadow_spec& spec)
{
	const int origin_x = -(picture.height + shape_margin);
	const int origin_y = -shape_margin;
	coverage_canvas canvas(origin_x, origin_y, picture.width + picture.height + 2 * shape_margin, picture.height + 2 * shape_margin);
	const float log_scale = spec.kind == shadow_kind::frame ? frame_log_scale : parts_log_scale;
	for (const auto& log : spec.logs)
	{
		// The band is as wide as the reference's whole-sub-pixel line; its ends round to the exact width
		const float width = log[6] * log_scale;
		const float line_half = std::trunc(width * supersample) / (2.0f * supersample);
		canvas.log(project(log[0], log[1], log[2]), project(log[3], log[4], log[5]), line_half, width / 2.0f);
	}
	for (const auto& face : spec.faces)
	{
		std::vector<ground_point> points;
		points.reserve(face.size());
		for (const auto& corner : face)
			points.push_back(project(corner[0], corner[1], corner[2]));
		canvas.polygon(points);
	}
	for (const auto& round : spec.rounds)
	{
		for (int i = 0; i <= round_steps; i++)
		{
			const float t = static_cast<float>(i) / round_steps;
			const auto lerp = [t](float a, float b) { return a + (b - a) * t; };
			const float r = lerp(round[3], round[7]);
			canvas.disc(project(lerp(round[0], round[4]), lerp(round[1], round[5]), lerp(round[2], round[6])), r, r * spec.flat);
		}
	}
	shadow_mask mask = canvas.resolve();
	if (spec.stones >= 0)
		mask = merge(mask, ground_mask(picture, spec.slope, spec.stones));
	return mask;
}

/// <summary>Dock shadow (the reference's deck_of and shadow): the deck shifted by (shift_x, shift_y), each leg pixel leaning
/// back to its foot in proportion to its height under the deck's lower edge.</summary>
static shadow_mask deck_mask(const picture_alpha& picture, const shadow_spec& spec)
{
	const int w = picture.width;
	const int h = picture.height;
	if (w == 0 || h == 0 || spec.leg <= 0.0f)
		return {};
	const auto drawn = [&picture, w](int x, int y) { return picture.at(std::clamp(x, 0, w - 1), y); };
	// Opening by a horizontal bar: erode (every pixel of the bar drawn), then dilate (any), edges repeated
	std::vector<std::uint8_t> eroded(static_cast<std::size_t>(w) * h, 0);
	for (int y = 0; y < h; y++)
	{
		for (int x = 0; x < w; x++)
		{
			bool all = true;
			for (int k = -deck_bar_half; k <= deck_bar_half && all; k++)
				all = drawn(x + k, y);
			eroded[y * w + x] = all ? 1 : 0;
		}
	}
	std::vector<double> edge(w, 0.0);
	for (int x = 0; x < w; x++)
	{
		for (int y = h - 1; y >= 0; y--)
		{
			bool any = false;
			for (int k = -deck_bar_half; k <= deck_bar_half && !any; k++)
				any = eroded[y * w + std::clamp(x + k, 0, w - 1)] != 0;
			if (any)
			{
				edge[x] = static_cast<double>(y + 1);
				break;
			}
		}
	}
	// A running median over 31 columns, edges repeated
	std::vector<double> lower(w, 0.0);
	std::vector<double> window;
	for (int x = 0; x < w; x++)
	{
		window.clear();
		for (int k = -deck_median_half; k <= deck_median_half; k++)
			window.push_back(edge[std::clamp(x + k, 0, w - 1)]);
		std::nth_element(window.begin(), window.begin() + deck_median_half, window.end());
		lower[x] = window[deck_median_half];
	}

	const int width = w + deck_extra;
	const int height = h + deck_extra;
	std::vector<std::uint8_t> bits(static_cast<std::size_t>(width) * height, 0);
	constexpr double steps[] = {0.0, 0.25, 0.5, 0.75};
	constexpr double nudges[] = {0.0, 0.5};
	const double leg_height = spec.leg;
	for (int y = 0; y < h; y++)
	{
		for (int x = 0; x < w; x++)
		{
			if (!picture.at(x, y))
				continue;
			const double t = std::clamp((static_cast<double>(y) - lower[x]) / leg_height, 0.0, 1.0);
			const bool leg = t > 0.0;
			for (const double s : steps)
			{
				for (const double o : nudges)
				{
					const double tt = leg ? std::clamp(t + s / leg_height, 0.0, 1.0) : 0.0;
					// Rounded half to even, as the reference's np.round
					const int col = static_cast<int>(std::nearbyint(x + (leg ? o : 0.0) + (1.0 - tt) * spec.shift_x)) + deck_pad;
					const int row = static_cast<int>(std::nearbyint(y + (leg ? s : 0.0) + (1.0 - tt) * spec.shift_y));
					if (row < 0 || row >= height || col < 0 || col >= width)
						continue;
					bits[row * width + col] = 1;
					bits[row * width + std::min(col + (leg ? 1 : 0), width - 1)] = 1;
				}
			}
		}
	}
	return crop(bits, width, height, -deck_pad, 0);
}

shadow_mask build_shadow_mask(const picture_alpha& picture, const shadow_spec& spec)
{
	if (picture.width <= 0 || picture.height <= 0)
		return {};
	switch (spec.kind)
	{
	case shadow_kind::tree: return tree_mask(picture, spec);
	case shadow_kind::frame:
	case shadow_kind::parts: return shape_mask(picture, spec);
	case shadow_kind::ground: return ground_mask(picture, spec.slope, 0);
	case shadow_kind::deck: return deck_mask(picture, spec);
	}
	return {};
}

}
