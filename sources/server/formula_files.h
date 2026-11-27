#pragma once

#include <filesystem>
#include <string_view>

namespace hb::shared { class formula_engine; }

namespace hb::server
{
	// Where the server finds the formula files (d-044 amendment), relative to the working directory: every *.json file
	// in it, shipped from staged/server/formulas/.
	inline constexpr std::string_view formulas_folder = "formulas";

	// Clears the engine and adds every formula of the folder's *.json files. Each file is a JSON object (comments
	// allowed) of formula id -> { "expression": "...", "description": "..." }, the description optional; an id is unique
	// across the folder. Any fault in any file refuses the whole load: false after logging every fault found.
	// Scaling profiles and validate() are the caller's, as before.
	[[nodiscard]] bool load_formula_files(const std::filesystem::path& folder, hb::shared::formula_engine& engine);

} // namespace hb::server
