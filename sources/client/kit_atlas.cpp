#include "kit_atlas.h"

#include "asset_library.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <vector>

namespace hb::client
{

constexpr int atlas_gap = 2;
constexpr int atlas_shelf_width = 4096;

void kit_atlas::add(std::string_view entry)
{
	if (m_rects.find(entry) != m_rects.end())
		return;
	const std::optional<sheet_info> sheet = asset_library::get().sheet(entry);
	if (!sheet || sheet->width == 0 || sheet->height == 0)
		throw std::runtime_error("picture missing from the asset archives: " + std::string(entry));
	m_rects.emplace(std::string(entry), hb::shared::geometry::GameRectangle(0, 0, sheet->width, sheet->height));
}

void kit_atlas::pack()
{
	// Shelves, tallest pictures first
	std::vector<std::pair<const std::string, hb::shared::geometry::GameRectangle>*> order;
	order.reserve(m_rects.size());
	for (auto& item : m_rects)
		order.push_back(&item);
	std::stable_sort(order.begin(), order.end(), [](const auto* a, const auto* b) { return a->second.height > b->second.height; });

	int x = 0, y = 0, shelf_h = 0, width = 0;
	for (auto* item : order)
	{
		hb::shared::geometry::GameRectangle& r = item->second;
		if (x > 0 && x + r.width > atlas_shelf_width)
		{
			x = 0;
			y += shelf_h + atlas_gap;
			shelf_h = 0;
		}
		r.x = x;
		r.y = y;
		x += r.width + atlas_gap;
		shelf_h = (std::max)(shelf_h, r.height);
		width = (std::max)(width, r.x + r.width);
	}

	m_pixels.width = width;
	m_pixels.height = y + shelf_h;
	m_pixels.rgba.assign(static_cast<std::size_t>(m_pixels.width) * static_cast<std::size_t>(m_pixels.height) * 4, 0);
	for (const auto& [entry, r] : m_rects)
	{
		const hb::shared::render::image_pixels picture = asset_library::get().sheet_pixels(entry);
		if (picture.width != r.width || picture.height != r.height)
			throw std::runtime_error("cannot read the picture " + entry);
		const std::size_t row_bytes = static_cast<std::size_t>(r.width) * 4;
		for (int row = 0; row < r.height; row++)
		{
			const auto from = picture.rgba.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(row) * row_bytes);
			const std::size_t to = (static_cast<std::size_t>(r.y + row) * static_cast<std::size_t>(m_pixels.width)
				+ static_cast<std::size_t>(r.x)) * 4;
			std::copy(from, from + static_cast<std::ptrdiff_t>(row_bytes), m_pixels.rgba.begin() + static_cast<std::ptrdiff_t>(to));
		}
	}
}

hb::shared::geometry::GameRectangle kit_atlas::where(std::string_view entry) const
{
	const auto it = m_rects.find(entry);
	if (it == m_rects.end())
		throw std::runtime_error("picture not in the kit atlas: " + std::string(entry));
	return it->second;
}

}
