#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "primitive_types.h"
#include "sprite_types.h"

namespace hb::hba
{
class archive;
struct spritesheet_meta;
}

namespace hb::client
{

/// <summary>A spritesheet entry's sizes and frame table, read from the archive's meta; no pixels are decoded.</summary>
/// <tags>sprite sheet, frames, pivot, assets</tags>
/// <remarks>Frames are in sheet pixels, in the order the entry stores them. logical_* is the on-screen footprint and
/// equals width/height unless the sheet is high resolution.</remarks>
struct sheet_info
{
	std::uint16_t width = 0;
	std::uint16_t height = 0;
	std::uint16_t logical_width = 0;
	std::uint16_t logical_height = 0;
	std::vector<hb::shared::sprite::SpriteRect> frames;
};

/// <summary>The client's only source of assets: the mounted .hba archives of data/.</summary>
/// <tags>assets, archives, hba, startup</tags>
/// <remarks>An entry path is tree-relative with its pack first (general/fonts/avqest.ttf). There is no fallback to loose files.</remarks>
class asset_library
{
public:
	static asset_library& get();

	asset_library() = default;
	~asset_library();
	asset_library(const asset_library&) = delete;
	asset_library& operator=(const asset_library&) = delete;

	/// <summary>Mounts general.hba from data_dir, reads general/master.json and mounts every pack it lists.</summary>
	/// <remarks>Throws std::runtime_error naming the file or entry that failed.</remarks>
	void open(const std::filesystem::path& data_dir);

	/// <summary>The bytes of an entry. Throws std::runtime_error ("asset missing: path") when the pack or entry is absent.</summary>
	std::vector<std::uint8_t> read(std::string_view path) const;

	/// <summary>An entry read as text. Throws like read.</summary>
	std::string read_text(std::string_view path) const;

	/// <summary>An entry's bytes, read once and kept for the life of the library (fonts are opened several times). Throws like read.</summary>
	std::shared_ptr<const std::vector<std::uint8_t>> read_shared(std::string_view path);

	/// <summary>A spritesheet entry's sizes and frames (every .png of the archives is one); nullopt when the entry is absent
	/// or is not a spritesheet. Never throws.</summary>
	std::optional<sheet_info> sheet(std::string_view path) const;

	/// <summary>A spritesheet entry's raw RGBA8 pixels, row by row; width 0 when the entry is absent, not a spritesheet or
	/// cannot be read (a read failure is logged). Never throws.</summary>
	hb::shared::render::image_pixels sheet_pixels(std::string_view path) const;

private:
	/// <summary>The pack an entry path names (its first segment), or nullptr.</summary>
	const hb::hba::archive* pack_of(std::string_view path) const;

	/// <summary>The spritesheet meta of the entry at path, or nullptr when it is absent or not a spritesheet.</summary>
	const hb::hba::spritesheet_meta* sheet_meta(std::string_view path) const;

	std::map<std::string, std::unique_ptr<hb::hba::archive>, std::less<>> m_packs;
	std::map<std::string, std::shared_ptr<const std::vector<std::uint8_t>>, std::less<>> m_shared;
	std::mutex m_shared_mutex;
};

}
