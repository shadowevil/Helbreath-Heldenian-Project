#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace hb::hba
{
class archive;
}

namespace hb::client
{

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

private:
	std::map<std::string, std::unique_ptr<hb::hba::archive>, std::less<>> m_packs;
	std::map<std::string, std::shared_ptr<const std::vector<std::uint8_t>>, std::less<>> m_shared;
	std::mutex m_shared_mutex;
};

}
