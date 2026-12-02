#include "sfml_sheet_cache.h"
#include "sfml_texture.h"
#include "log.h"

#include <cstddef>

namespace hb::shared::sprite
{

std::unique_ptr<sfml_sheet> sfml_sheet::create(sf::Image image, int art_scale, std::string_view name)
{
	const sf::Vector2u size = image.getSize();
	if (size.x == 0 || size.y == 0)
	{
		hb::logger::warn("Sprite image is empty or unreadable: {}", name);
		return nullptr;
	}
	// Halving a sheet would move every frame rect and the hit image with it, so a sheet past the GPU limit is not drawn
	const unsigned int max_size = sf::Texture::getMaximumSize();
	if (size.x > max_size || size.y > max_size)
	{
		hb::logger::warn("Sprite image {}x{} exceeds the GPU texture limit {}, not drawn: {}", size.x, size.y, max_size, name);
		return nullptr;
	}

	std::unique_ptr<sfml_sheet> sheet(new sfml_sheet());

	// The art keys transparent texels white; bleed them before upload so a scaled draw has no light fringe
	// (HH-0203). Pixel art samples bilinear only at one-texel reach; a high-resolution sheet is mipmapped
	// and reaches further. The hit image reads alpha only, which the bleed keeps.
	bleed_transparent_rgb(image, art_scale > 1 ? bleed_mipmap_rings : bleed_bilinear_rings);
	if (!sheet->m_texture.loadFromImage(image))
	{
		hb::logger::warn("Sprite image failed to upload: {}", name);
		return nullptr;
	}

	// Pixel art stays nearest (crisp, no edge bleed). A high-resolution sheet is always drawn scaled,
	// so it samples smooth with mipmaps; its frames are packed with gaps for that (HH-0083).
	// Mipmaps are a quality improvement only; without them the sheet still draws.
	sheet->m_texture.setSmooth(art_scale > 1);
	const bool mipmapped = art_scale > 1 && sheet->m_texture.generateMipmap();
	sheet->m_hit_image = std::move(image);

	// RGBA8 texture on the GPU (a mip chain adds a third), and the same-size hit image in memory
	sheet->m_cpu_bytes = static_cast<std::uint64_t>(size.x) * size.y * 4;
	sheet->m_gpu_bytes = mipmapped ? sheet->m_cpu_bytes * 4 / 3 : sheet->m_cpu_bytes;
	s_resident_gpu_bytes += sheet->m_gpu_bytes;
	s_resident_cpu_bytes += sheet->m_cpu_bytes;
	return sheet;
}

sfml_sheet::~sfml_sheet()
{
	// Sprite quads still queued from the sheet draw before its texture goes
	SFMLTexture::release(m_texture);
	s_resident_gpu_bytes -= m_gpu_bytes;
	s_resident_cpu_bytes -= m_cpu_bytes;
}

void sfml_sheet_cache::forget_failure(std::string_view entry)
{
	const auto failed = m_failed.find(entry);
	if (failed != m_failed.end())
		m_failed.erase(failed);
}

std::shared_ptr<sfml_sheet> sfml_sheet_cache::acquire(std::string_view entry, int art_scale, bool& uploaded)
{
	uploaded = false;
	const auto known = m_sheets.find(entry);
	if (known != m_sheets.end())
	{
		if (std::shared_ptr<sfml_sheet> sheet = known->second.lock())
			return sheet;
	}
	if (m_failed.contains(entry))
		return nullptr;

	const auto fail = [this, entry]() -> std::shared_ptr<sfml_sheet>
	{
		m_failed.emplace(entry);
		return nullptr;
	};
	if (!m_source)
	{
		hb::logger::warn("Sprite sheet requested before a sheet source was set: {}", entry);
		return fail();
	}

	const hb::shared::render::image_pixels pixels = m_source(entry);
	if (pixels.width <= 0 || pixels.height <= 0)
	{
		hb::logger::warn("Sprite sheet missing from the asset archives: {}", entry);
		return fail();
	}
	if (pixels.rgba.size() != static_cast<std::size_t>(pixels.width) * static_cast<std::size_t>(pixels.height) * 4)
	{
		hb::logger::warn("Sprite sheet pixels do not match its {}x{} size: {}", pixels.width, pixels.height, entry);
		return fail();
	}

	sf::Image image({static_cast<unsigned int>(pixels.width), static_cast<unsigned int>(pixels.height)}, pixels.rgba.data());
	std::shared_ptr<sfml_sheet> sheet = sfml_sheet::create(std::move(image), art_scale, entry);
	if (!sheet)
		return fail();
	uploaded = true;
	if (known != m_sheets.end())
		known->second = sheet;
	else
		m_sheets.emplace(std::string(entry), sheet);
	return sheet;
}

}
