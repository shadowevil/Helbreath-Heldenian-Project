#pragma once

#include "sprite_factory.h"

#include <SFML/Graphics/Image.hpp>
#include <SFML/Graphics/Texture.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace hb::shared::sprite
{

/// <summary>One sprite image on the GPU, with the CPU copy hit tests read; shared by every sprite cut from it.</summary>
/// <tags>sprite sheet, texture, hit test, residency</tags>
/// <remarks>Counts its bytes into the process-wide resident totals (SFMLSprite::resident_gpu_bytes) for its life, once
/// however many sprites show it.</remarks>
class sfml_sheet
{
public:
	/// <summary>Uploads image (transparent texels bled first) for sprites at this art scale. nullptr, with a warning naming
	/// name, when the image is empty, larger than the GPU texture limit or the upload fails.</summary>
	static std::unique_ptr<sfml_sheet> create(sf::Image image, int art_scale, std::string_view name);

	~sfml_sheet();
	sfml_sheet(const sfml_sheet&) = delete;
	sfml_sheet& operator=(const sfml_sheet&) = delete;

	sf::Texture& texture() { return m_texture; }
	const sf::Image& hit_image() const { return m_hit_image; }

	static std::uint64_t resident_gpu_bytes() { return s_resident_gpu_bytes; }
	static std::uint64_t resident_cpu_bytes() { return s_resident_cpu_bytes; }

private:
	sfml_sheet() = default;

	sf::Texture m_texture;
	sf::Image m_hit_image;
	std::uint64_t m_gpu_bytes = 0;
	std::uint64_t m_cpu_bytes = 0;
	static inline std::uint64_t s_resident_gpu_bytes = 0;
	static inline std::uint64_t s_resident_cpu_bytes = 0;
};

/// <summary>The loaded spritesheet entries, one sfml_sheet per entry path, read through the sheet source.</summary>
/// <tags>sprite sheet, asset archive, shared texture, residency</tags>
/// <remarks>Each loaded sprite holds a shared_ptr to its sheet (the ownership is shared, as asset_library::read_shared's
/// is); the cache only watches it, so a sheet stays resident while any sprite of it is loaded and is freed when the last
/// one unloads. An entry that failed warns once and is not read again until forget_failure (ISprite::Restore). Game
/// thread only, like sprite drawing.</remarks>
class sfml_sheet_cache
{
public:
	void set_source(sheet_source source) { m_source = std::move(source); }

	/// <summary>The sheet of entry, read and uploaded when no sprite holds it; nullptr when it cannot be had. uploaded is
	/// set true only when this call read and uploaded the sheet.</summary>
	std::shared_ptr<sfml_sheet> acquire(std::string_view entry, int art_scale, bool& uploaded);

	/// <summary>Lets the next acquire of entry try again after a failure.</summary>
	void forget_failure(std::string_view entry);

private:
	sheet_source m_source;
	std::map<std::string, std::weak_ptr<sfml_sheet>, std::less<>> m_sheets;
	std::set<std::string, std::less<>> m_failed;
};

}
