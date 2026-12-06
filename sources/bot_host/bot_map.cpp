// bot_map.cpp: .amd reading and the map cache. Layout notes: bot_map.h.

#include "bot_map.h"
#include "bot_log_channels.h"
#include "game/direction_helpers.h"
#include "log.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <deque>
#include <fstream>
#include <iterator>
#include <optional>
#include <system_error>

namespace hb::bot_host
{

constexpr std::size_t amd_header_size = 256;
constexpr std::size_t amd_flags_byte = 8;
constexpr int max_map_side = 1000;   // sanity bound on a header's sizes

std::string lowercase_map_name(std::string_view name)
{
	std::string lower(name);
	std::transform(lower.begin(), lower.end(), lower.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return lower;
}

/// <summary>The number after "key" (and its '=') in an .amd header, as the server's tokenizer reads it.</summary>
static std::optional<int> header_value(std::string_view header, std::string_view key)
{
	const std::size_t at = header.find(key);
	if (at == std::string_view::npos) return std::nullopt;
	std::size_t pos = at + key.size();
	while (pos < header.size() && (header[pos] == ' ' || header[pos] == '=' || header[pos] == '\t' || header[pos] == '\r'
		|| header[pos] == '\n'))
	{
		++pos;
	}
	int value = 0;
	const auto [end, ec] = std::from_chars(header.data() + pos, header.data() + header.size(), value);
	if (ec != std::errc{}) return std::nullopt;
	return value;
}

std::unique_ptr<map_grid> map_grid::load(const std::filesystem::path& file, std::string name)
{
	std::ifstream in(file, std::ios::binary);
	if (!in)
	{
		hb::logger::error<hb::log_channel::sessions>("map {}: cannot read {}", name, file.string());
		return nullptr;
	}
	const std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	if (bytes.size() < amd_header_size)
	{
		hb::logger::error<hb::log_channel::sessions>("map {}: {} is shorter than its header", name, file.string());
		return nullptr;
	}

	std::string header(bytes.data(), amd_header_size);
	std::replace(header.begin(), header.end(), '\0', ' ');
	const auto size_x = header_value(header, "MAPSIZEX");
	const auto size_y = header_value(header, "MAPSIZEY");
	const auto tile_size = header_value(header, "TILESIZE");
	if (!size_x || !size_y || !tile_size || *size_x <= 0 || *size_y <= 0 || *size_x > max_map_side || *size_y > max_map_side
		|| *tile_size <= static_cast<int>(amd_flags_byte))
	{
		hb::logger::error<hb::log_channel::sessions>("map {}: {} has no usable header", name, file.string());
		return nullptr;
	}

	const std::size_t tiles = static_cast<std::size_t>(*size_x) * static_cast<std::size_t>(*size_y);
	const std::size_t expected = amd_header_size + tiles * static_cast<std::size_t>(*tile_size);
	if (bytes.size() != expected)
	{
		hb::logger::error<hb::log_channel::sessions>("map {}: {} is {} bytes, its header says {}", name, file.string(), bytes.size(),
			expected);
		return nullptr;
	}

	auto grid = std::unique_ptr<map_grid>(new map_grid());
	grid->m_name = std::move(name);
	grid->m_size_x = *size_x;
	grid->m_size_y = *size_y;
	grid->m_flags.resize(tiles);
	for (std::size_t i = 0; i < tiles; ++i)
	{
		grid->m_flags[i] = static_cast<std::uint8_t>(bytes[amd_header_size + i * static_cast<std::size_t>(*tile_size) + amd_flags_byte]);
	}
	grid->label_regions();
	return grid;
}

void map_grid::label_regions()
{
	namespace dir = hb::shared::direction;
	m_region.assign(m_flags.size(), 0);
	std::uint32_t next_label = 0;
	std::deque<tile_pos> frontier;
	for (int y = 0; y < m_size_y; ++y)
	{
		for (int x = 0; x < m_size_x; ++x)
		{
			if (!walkable(x, y) || m_region[index(x, y)] != 0) continue;
			m_region[index(x, y)] = ++next_label;
			frontier.push_back({x, y});
			while (!frontier.empty())
			{
				const tile_pos at = frontier.front();
				frontier.pop_front();
				for (int d = dir::north; d <= dir::northwest; ++d)
				{
					const int nx = at.x + dir::OffsetX[d];
					const int ny = at.y + dir::OffsetY[d];
					if (!walkable(nx, ny) || m_region[index(nx, ny)] != 0) continue;
					m_region[index(nx, ny)] = next_label;
					frontier.push_back({nx, ny});
				}
			}
		}
	}
}

bool map_grid::statically_reachable(tile_pos from, tile_pos to) const
{
	namespace dir = hb::shared::direction;
	const std::uint32_t target = region(to.x, to.y);
	if (target == 0) return false;
	if (from == to || region(from.x, from.y) == target) return true;
	if (region(from.x, from.y) != 0) return false;
	for (int d = dir::north; d <= dir::northwest; ++d)
	{
		if (region(from.x + dir::OffsetX[d], from.y + dir::OffsetY[d]) == target) return true;
	}
	return false;
}

/// <summary>Whether a name can only name a file in the mapdata folder: [a-z0-9_]+ after lowercasing.</summary>
static bool safe_map_name(std::string_view name)
{
	return !name.empty() && std::all_of(name.begin(), name.end(),
		[](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

const map_grid* map_cache::get(std::string_view name)
{
	const std::string key = lowercase_map_name(name);
	if (!safe_map_name(key))
	{
		hb::logger::warn<hb::log_channel::sessions>("map name '{}' is not [a-z0-9_]+; not loaded", key);
		return nullptr;   // not cached, so odd names cannot grow the cache
	}
	const auto found = m_maps.find(key);
	if (found != m_maps.end()) return found->second.get();

	auto grid = map_grid::load(m_dir / (key + ".amd"), key);
	const map_grid* result = grid.get();
	m_maps.emplace(key, std::move(grid));
	return result;
}

} // namespace hb::bot_host
