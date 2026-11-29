#include "formula_files.h"

#include "formula_engine.h"
#include "json.hpp"
#include "log.h"

#include <algorithm>
#include <exception>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <system_error>
#include <vector>

namespace hb::server
{
	namespace
	{
		struct formula_entry
		{
			std::string expression;
			std::string description;
			std::string file;
		};

		using json = nlohmann::json;

		/// <summary>Checks one formula value ({ expression, description }); returns an empty string when it is valid, else the fault.</summary>
		std::string check_formula(const json& value)
		{
			if (!value.is_object())
				return "must be an object with an \"expression\"";
			for (const auto& [key, field] : value.items())
			{
				if (key != "expression" && key != "description")
					return "has an unknown key \"" + key + "\"";
				if (!field.is_string())
					return "\"" + key + "\" must be a string";
			}
			const auto expression = value.find("expression");
			if (expression == value.end() || expression->get_ref<const std::string&>().empty())
				return "has no \"expression\"";
			return {};
		}

		/// <summary>Adds one file's formulas to the map; false after logging each fault in it.</summary>
		bool read_formula_file(const std::filesystem::path& file, std::map<std::string, formula_entry>& formulas)
		{
			const std::string name = file.filename().string();
			std::ifstream stream(file, std::ios::binary);
			if (!stream)
			{
				hb::logger::error("formulas: {}: the file cannot be read", name);
				return false;
			}
			const std::string bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());

			// nlohmann keeps the last of two equal keys; the parse callback sees every formula id as it is read
			std::set<std::string> ids;
			std::string repeated;
			json document;
			try
			{
				const json::parser_callback_t note_ids = [&](int depth, json::parse_event_t event, json& parsed)
				{
					if (event == json::parse_event_t::key && depth == 1 && !ids.insert(parsed.get<std::string>()).second
						&& repeated.empty())
						repeated = parsed.get<std::string>();
					return true;
				};
				// allow_exceptions=true, ignore_comments=true, as server.json is read
				document = json::parse(bytes, note_ids, true, true);
			}
			catch (const std::exception& failure)
			{
				hb::logger::error("formulas: {}: not valid JSON - {}", name, failure.what());
				return false;
			}
			if (!repeated.empty())
			{
				hb::logger::error("formulas: {}: formula '{}' is defined twice", name, repeated);
				return false;
			}
			if (!document.is_object() || document.empty())
			{
				hb::logger::error("formulas: {}: the file must be an object of formulas (id -> {{ \"expression\": ... }})",
					name);
				return false;
			}

			bool ok = true;
			for (const auto& [id, value] : document.items())
			{
				if (id.empty())
				{
					hb::logger::error("formulas: {}: a formula has an empty id", name);
					ok = false;
					continue;
				}
				const std::string fault = check_formula(value);
				if (!fault.empty())
				{
					hb::logger::error("formulas: {}: formula '{}' {}", name, id, fault);
					ok = false;
					continue;
				}
				const auto earlier = formulas.find(id);
				if (earlier != formulas.end())
				{
					hb::logger::error("formulas: {}: formula '{}' is already defined in {}", name, id, earlier->second.file);
					ok = false;
					continue;
				}
				formulas.emplace(id, formula_entry{ value.at("expression").get<std::string>(),
					value.value("description", std::string()), name });
			}
			return ok;
		}
	}

	bool load_formula_files(const std::filesystem::path& folder, hb::shared::formula_engine& engine)
	{
		engine.clear();

		std::error_code code;
		if (!std::filesystem::is_directory(folder, code))
		{
			hb::logger::error("formulas: folder {} is missing", folder.generic_string());
			return false;
		}
		// increment(code), not a range-for: the range-for's increment throws filesystem_error
		std::vector<std::filesystem::path> files;
		for (std::filesystem::directory_iterator it(folder, code), end; !code && it != end; it.increment(code))
		{
			std::error_code entry_code;
			if (it->is_regular_file(entry_code) && it->path().extension() == ".json")
				files.push_back(it->path());
		}
		if (code)
		{
			hb::logger::error("formulas: folder {} cannot be listed: {}", folder.generic_string(), code.message());
			return false;
		}
		if (files.empty())
		{
			hb::logger::error("formulas: folder {} holds no .json files", folder.generic_string());
			return false;
		}
		std::sort(files.begin(), files.end());

		// Every file is read so that every fault is logged; one fault refuses the load
		std::map<std::string, formula_entry> formulas;
		bool ok = true;
		for (const auto& file : files)
			ok = read_formula_file(file, formulas) && ok;
		if (!ok)
			return false;

		// Added in id order, the order the gamedata.db table was read in; the balance hash serializes the engine's
		// unordered map, so the insertion order is kept as it was
		for (const auto& [id, formula] : formulas)
		{
			if (!engine.add_formula(id, formula.expression, formula.description))
			{
				hb::logger::error("formulas: {}: formula '{}' does not parse", formula.file, id);
				return false;
			}
		}
		return true;
	}

} // namespace hb::server
