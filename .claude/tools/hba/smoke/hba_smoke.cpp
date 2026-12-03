// Smoke check of the vendored hba-lib (HH-0616): mount an archive, count its entries, and read every spritesheet's
// pixels, checking each against its sheet size and frame table. Usage: hba_smoke <archive.hba>. Exit 0 when all is well.
#include <hba/archive.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <variant>
#include <vector>

int main(int argc, char** argv)
{
	if (argc != 2)
	{
		std::fprintf(stderr, "usage: hba_smoke <archive.hba>\n");
		return 2;
	}
	try
	{
		const hb::hba::archive arc = hb::hba::archive::mount(argv[1]);
		std::size_t sheets = 0, frames = 0, bad = 0;
		for (const hb::hba::entry* e : arc.entries())
		{
			const auto* meta = std::get_if<hb::hba::spritesheet_meta>(&e->meta);
			if (meta == nullptr)
				continue;
			const std::vector<std::uint8_t> pixels = arc.materialize(e->path);
			bool ok = pixels.size() == static_cast<std::size_t>(meta->sheet_w) * meta->sheet_h * 4 && !meta->frames.empty();
			for (const hb::hba::frame& f : meta->frames)
				ok = ok && f.x + f.w <= meta->sheet_w && f.y + f.h <= meta->sheet_h;
			if (!ok)
			{
				++bad;
				std::fprintf(stderr, "bad: %s\n", e->path.c_str());
			}
			++sheets;
			frames += meta->frames.size();
		}
		std::printf("%zu entries, %zu spritesheets, %zu frames, %zu bad\n", arc.size(), sheets, frames, bad);
		return bad == 0 && sheets > 0 ? 0 : 1;
	}
	catch (const std::exception& err)
	{
		std::fprintf(stderr, "error: %s\n", err.what());
		return 1;
	}
}
