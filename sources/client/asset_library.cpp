#include "asset_library.h"

#include "game_fonts.h"
#include "hba/archive.h"
#include "json.hpp"
#include "localization.h"
#include "log.h"
#include "text_renderer.h"

#include <array>
#include <stdexcept>
#include <utility>
#include <variant>

namespace hb::client
{

asset_library& asset_library::get()
{
	static asset_library instance;
	return instance;
}

asset_library::~asset_library() = default;

/// <summary>Entries the client cannot run without: its animation, item sprite and sound tables, and every font it loads.</summary>
/// <remarks>Checked at open so a damaged archive stops the client with a message naming the entry. screen_login's face is a
/// file-local constant, so it is repeated here; panel_kit's text recipes use only the bundled and serif regular faces.</remarks>
static std::vector<std::string_view> required_entries()
{
	std::vector<std::string_view> entries{
		"general/config/animations.json",
		"general/config/item_sprite_metadata.json",
		"general/config/sounds.json",
		hb::shared::text::bundled_font_path,
		hb::shared::text::bundled_bold_font_path,
		hb::shared::text::serif_font_path,
		hb::shared::text::serif_bold_font_path,
		"general/fonts/copperplate_cc_bold.otf",
	};
	for (const GameFont::pixel_font_spec& spec : GameFont::pixel_fonts)
	{
		entries.push_back(spec.path);
	}
	return entries;
}

void asset_library::open(const std::filesystem::path& data_dir)
{
	constexpr std::string_view master_entry = "general/master.json";
	constexpr std::string_view localization_entry = "general/localization/client.jsonl";

	const auto mount = [](const std::filesystem::path& file)
	{
		try
		{
			return std::make_unique<hb::hba::archive>(hb::hba::archive::mount(file));
		}
		catch (const std::exception& e)
		{
			throw std::runtime_error("cannot mount " + file.generic_string() + ": " + e.what());
		}
	};

	std::map<std::string, std::unique_ptr<hb::hba::archive>, std::less<>> packs;
	auto general = mount(data_dir / "general.hba");
	// Load the game's catalog before creating the window. Archive errors use the embedded startup catalog.
	try
	{
		const auto catalog = general->materialize(localization_entry);
		if (catalog.empty()) throw std::runtime_error("catalog is empty");
		localization::get().load(std::string(catalog.begin(), catalog.end()));
	}
	catch (const std::exception& error)
	{
		throw std::runtime_error("cannot read " + std::string(localization_entry) + " from "
			+ (data_dir / "general.hba").generic_string() + ": " + error.what());
	}
	if (!general->find(master_entry))
	{
		throw std::runtime_error("asset missing: " + std::string(master_entry) + " in " + (data_dir / "general.hba").generic_string());
	}

	nlohmann::json master;
	try
	{
		const std::vector<std::uint8_t> bytes = general->materialize(master_entry);
		master = nlohmann::json::parse(bytes.begin(), bytes.end());
		for (const auto& [name, pack] : master.at("packs").items())
		{
			const std::string file = pack.at("archive").get<std::string>();
			if (file == "general.hba")
			{
				continue;
			}
			packs.emplace(name, mount(data_dir / file));
		}
	}
	catch (const nlohmann::json::exception& e)
	{
		throw std::runtime_error("malformed " + std::string(master_entry) + ": " + e.what());
	}
	packs["general"] = std::move(general);

	for (const std::string_view entry : required_entries())
	{
		const auto pack = packs.find(entry.substr(0, entry.find('/')));
		if (pack == packs.end() || !pack->second->find(entry))
		{
			throw std::runtime_error("asset missing: " + std::string(entry));
		}
	}

	m_packs = std::move(packs);
	const std::lock_guard lock(m_shared_mutex);
	m_shared.clear();
}

std::vector<std::uint8_t> asset_library::read(std::string_view path) const
{
	const auto pack = m_packs.find(path.substr(0, path.find('/')));
	if (pack == m_packs.end() || !pack->second->find(path))
	{
		throw std::runtime_error("asset missing: " + std::string(path));
	}
	return pack->second->materialize(path);
}

std::string asset_library::read_text(std::string_view path) const
{
	const std::vector<std::uint8_t> bytes = read(path);
	return {bytes.begin(), bytes.end()};
}

std::shared_ptr<const std::vector<std::uint8_t>> asset_library::read_shared(std::string_view path)
{
	const std::lock_guard lock(m_shared_mutex);
	const auto cached = m_shared.find(path);
	if (cached != m_shared.end())
	{
		return cached->second;
	}
	auto bytes = std::make_shared<const std::vector<std::uint8_t>>(read(path));
	m_shared.emplace(std::string(path), bytes);
	return bytes;
}

const hb::hba::archive* asset_library::pack_of(std::string_view path) const
{
	const auto pack = m_packs.find(path.substr(0, path.find('/')));
	return pack == m_packs.end() ? nullptr : pack->second.get();
}

const hb::hba::spritesheet_meta* asset_library::sheet_meta(std::string_view path) const
{
	const hb::hba::archive* pack = pack_of(path);
	const hb::hba::entry* entry = pack ? pack->find(path) : nullptr;
	return entry ? std::get_if<hb::hba::spritesheet_meta>(&entry->meta) : nullptr;
}

std::optional<sheet_info> asset_library::sheet(std::string_view path) const
{
	const hb::hba::spritesheet_meta* meta = sheet_meta(path);
	if (!meta)
	{
		return std::nullopt;
	}
	sheet_info info{meta->sheet_w, meta->sheet_h, meta->logical_w, meta->logical_h, {}};
	info.frames.reserve(meta->frames.size());
	for (const hb::hba::frame& f : meta->frames)
	{
		info.frames.push_back({f.x, f.y, f.w, f.h, f.pivot_x, f.pivot_y});
	}
	return info;
}

hb::shared::render::image_pixels asset_library::sheet_pixels(std::string_view path) const
{
	const hb::hba::spritesheet_meta* meta = sheet_meta(path);
	if (!meta)
	{
		return {};
	}
	try
	{
		return {meta->sheet_w, meta->sheet_h, pack_of(path)->materialize(path)};
	}
	catch (const std::exception& e)
	{
		hb::logger::warn("sprite sheet unreadable: {}: {}", path, e.what());
		return {};
	}
}

}
