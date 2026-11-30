#pragma once

#include <filesystem>
#include <string_view>

class CGame;

namespace hb::shared { class formula_engine; }

namespace hb::server
{
	// Where the server finds the formula files (d-044 amendment), relative to the working directory: every *.json file
	// in it, shipped from staged/server/formulas/.
	inline constexpr std::string_view formulas_folder = "formulas";

	/// <summary>Clears the engine and adds every formula of the folder's *.json files; false after logging every fault found.</summary>
	/// <tags>balance</tags>
	/// <remarks>Each file is a JSON object (comments allowed) of formula id -> { expression, description }, the description optional; an id is unique across the folder. Any fault in any file refuses the whole load. Scaling profiles and validate() are the caller's.</remarks>
	[[nodiscard]] bool load_formula_files(const std::filesystem::path& folder, hb::shared::formula_engine& engine);

} // namespace hb::server

namespace hb::server
{

bool reload_formulas(CGame& game);

} // namespace hb::server
