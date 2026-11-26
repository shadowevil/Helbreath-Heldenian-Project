#include "key_table.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>
#include <utility>

namespace hb::server::config::settings
{
	namespace
	{
		constexpr char path_separator = '.';
		constexpr int indent_width = 1;
		constexpr char indent_char = '\t';
		constexpr std::string_view secret_placeholder = "<redacted>";

		[[nodiscard]] bool has_low(double low) { return low > -no_bound; }
		[[nodiscard]] bool has_high(double high) { return high < no_bound; }

		// A bound as a person writes it: 100000, not 1e+05.
		[[nodiscard]] std::string bound_text(double bound)
		{
			return bound == std::floor(bound) ? std::format("{:.0f}", bound) : std::format("{}", bound);
		}

		// "0 to 1", "1 or more", "up to 5"; empty when there is no bound.
		[[nodiscard]] std::string range_text(double low, double high)
		{
			if (has_low(low) && has_high(high))
				return std::format("{} to {}", bound_text(low), bound_text(high));
			if (has_low(low))
				return std::format("{} or more", bound_text(low));
			if (has_high(high))
				return std::format("up to {}", bound_text(high));
			return {};
		}

		// Why `number` is outside [low, high]; empty when it is inside.
		[[nodiscard]] std::string range_fault(double number, double low, double high)
		{
			if (!std::isfinite(number))
				return "is not a finite number";
			if ((has_low(low) && number < low) || (has_high(high) && number > high))
				return std::format("is outside the range ({})", range_text(low, high));
			return {};
		}

		[[nodiscard]] std::vector<std::string> split_path(std::string_view path)
		{
			std::vector<std::string> parts;
			std::size_t start = 0;
			while (true)
			{
				const std::size_t end = path.find(path_separator, start);
				if (end == std::string_view::npos)
				{
					parts.emplace_back(path.substr(start));
					return parts;
				}
				parts.emplace_back(path.substr(start, end - start));
				start = end + 1;
			}
		}

		[[nodiscard]] std::optional<std::string> read_bytes(const std::filesystem::path& file)
		{
			std::ifstream stream(file, std::ios::binary);
			if (!stream)
				return std::nullopt;
			std::ostringstream text;
			text << stream.rdbuf();
			if (stream.bad())
				return std::nullopt;
			return text.str();
		}

		[[nodiscard]] std::string comment_of(const key_spec& spec)
		{
			std::string text = spec.description;
			if (!spec.unit.empty())
				text += std::format(" Unit: {}.", spec.unit);
			const std::string range = range_text(spec.low, spec.high);
			if (!range.empty())
				text += std::format(" Range: {}.", range);
			if (!spec.choices.empty())
			{
				std::string choices;
				for (const std::string& choice : spec.choices)
					choices += choices.empty() ? std::format("\"{}\"", choice) : std::format(", \"{}\"", choice);
				text += std::format(" One of: {}.", choices);
			}
			if (spec.max_length > 0)
				text += std::format(" At most {} characters.", spec.max_length);
			if (spec.kind == value_kind::record_list)
			{
				std::string fields;
				for (const record_field& field : spec.fields)
				{
					const std::string field_range = range_text(field.low, field.high);
					const std::string item = field_range.empty() ? field.name
						: std::format("{} ({})", field.name, field_range);
					fields += fields.empty() ? item : ", " + item;
				}
				text += std::format(" Each entry: {}. At most {} entries.", fields, spec.max_entries);
			}
			return std::format("{} {}", text, key_table::reload_tag(spec));
		}
	} // namespace

	key_table::key_table(std::vector<key_spec> keys, std::vector<block_note> notes, std::vector<moved_key> moved)
		: m_keys(std::move(keys)), m_notes(std::move(notes)), m_moved(std::move(moved))
	{
		for (const key_spec& spec : m_keys)
		{
			node* at = &m_root;
			std::string walked;
			for (const std::string& part : split_path(spec.path))
			{
				walked = walked.empty() ? part : walked + path_separator + part;
				const auto found = std::find_if(at->children.begin(), at->children.end(),
					[&part](const node& child) { return child.name == part; });
				if (found != at->children.end())
				{
					at = &*found;
					continue;
				}
				at->children.push_back(node{part, walked, nullptr, {}});
				at = &at->children.back();
			}
			at->spec = &spec;
		}
	}

	const key_spec* key_table::find(std::string_view path) const
	{
		const auto found = std::find_if(m_keys.begin(), m_keys.end(),
			[path](const key_spec& spec) { return spec.path == path; });
		return found != m_keys.end() ? &*found : nullptr;
	}

	bool key_table::is_block_prefix(std::string_view path) const
	{
		return std::any_of(m_keys.begin(), m_keys.end(), [path](const key_spec& spec)
		{
			return spec.path.size() > path.size() && spec.path.starts_with(path) && spec.path[path.size()] == path_separator;
		});
	}

	const moved_key* key_table::moved_from(std::string_view path) const
	{
		const auto found = std::find_if(m_moved.begin(), m_moved.end(), [path](const moved_key& moved)
		{
			return path == moved.old_path ||
				(path.size() > moved.old_path.size() && path.starts_with(moved.old_path) &&
					path[moved.old_path.size()] == path_separator);
		});
		return found != m_moved.end() ? &*found : nullptr;
	}

	const std::string* key_table::note_of(std::string_view path) const
	{
		const auto found = std::find_if(m_notes.begin(), m_notes.end(),
			[path](const block_note& note) { return note.path == path; });
		return found != m_notes.end() ? &found->text : nullptr;
	}

	nlohmann::json key_table::defaults() const
	{
		nlohmann::json document = nlohmann::json::object();
		for (const key_spec& spec : m_keys)
			set_value(document, spec.path, spec.fallback);
		return document;
	}

	const nlohmann::json* key_table::value_at(const nlohmann::json& document, std::string_view path)
	{
		const nlohmann::json* at = &document;
		for (const std::string& part : split_path(path))
		{
			if (!at->is_object())
				return nullptr;
			const auto found = at->find(part);
			if (found == at->end())
				return nullptr;
			at = &*found;
		}
		return at;
	}

	void key_table::set_value(nlohmann::json& document, std::string_view path, const nlohmann::json& value)
	{
		nlohmann::json* at = &document;
		for (const std::string& part : split_path(path))
		{
			if (!at->is_object())
				*at = nlohmann::json::object();
			at = &(*at)[part];
		}
		*at = value;
	}

	std::string_view key_table::reload_tag(const key_spec& spec)
	{
		return spec.reload == reload_class::live ? "[live]" : "[needs a restart]";
	}

	std::string key_table::shown_value(const key_spec& spec, const nlohmann::json& value)
	{
		if (spec.secret)
			return std::string(secret_placeholder);
		return value.is_null() ? std::string("(unset)") : value.dump();
	}

	void key_table::write_node(const node& item, int depth, bool last, std::string& out) const
	{
		const std::string indent(static_cast<std::size_t>(depth) * indent_width, indent_char);
		const std::string_view comma = last ? "" : ",";
		if (item.spec != nullptr)
		{
			const nlohmann::json& value = item.spec->fallback;
			std::string shown = value.dump();
			if (item.spec->kind == value_kind::record_list && !value.empty())
			{
				// one entry per line, its fields in table order, so a schedule reads as a list
				const std::string inner(static_cast<std::size_t>(depth + 1) * indent_width, indent_char);
				shown = "[\n";
				for (std::size_t i = 0; i < value.size(); ++i)
				{
					std::string entry;
					for (const record_field& field : item.spec->fields)
					{
						const std::string pair = std::format("\"{}\": {}", field.name, value[i][field.name].dump());
						entry += entry.empty() ? pair : ", " + pair;
					}
					shown += std::format("{}{{{}}}{}\n", inner, entry, i + 1 == value.size() ? "" : ",");
				}
				shown += indent + "]";
			}
			out += std::format("{}// {}\n{}\"{}\": {}{}\n", indent, comment_of(*item.spec), indent, item.name, shown, comma);
			return;
		}
		if (const std::string* note = note_of(item.path); note != nullptr)
			out += std::format("{}// {}\n", indent, *note);
		out += std::format("{}\"{}\": {{\n", indent, item.name);
		for (std::size_t i = 0; i < item.children.size(); ++i)
			write_node(item.children[i], depth + 1, i + 1 == item.children.size(), out);
		out += std::format("{}}}{}\n", indent, comma);
	}

	std::string key_table::commented_template(std::span<const std::string> header) const
	{
		std::string out;
		for (const std::string& line : header)
			out += std::format("// {}\n", line);
		out += "{\n";
		for (std::size_t i = 0; i < m_root.children.size(); ++i)
			write_node(m_root.children[i], 1, i + 1 == m_root.children.size(), out);
		out += "}\n";
		return out;
	}

	void key_table::check_value(const key_spec& spec, const nlohmann::json& value, std::string_view source,
		std::vector<std::string>& faults) const
	{
		const auto fault = [&](std::string_view what)
		{
			faults.push_back(std::format("{}: '{}' {} (got {})", source, spec.path, what, shown_value(spec, value)));
		};
		switch (spec.kind)
		{
		case value_kind::boolean:
			if (!value.is_boolean())
				fault("must be true or false");
			break;
		case value_kind::integer:
			if (!value.is_number_integer())
			{
				fault("must be a whole number");
				break;
			}
			if (const std::string why = range_fault(value.get<double>(), spec.low, spec.high); !why.empty())
				fault(why);
			break;
		case value_kind::number:
			if (!value.is_number())
			{
				fault("must be a number");
				break;
			}
			if (const std::string why = range_fault(value.get<double>(), spec.low, spec.high); !why.empty())
				fault(why);
			break;
		case value_kind::text:
			if (!value.is_string())
			{
				fault("must be text in quotes");
				break;
			}
			if (!spec.choices.empty() &&
				std::find(spec.choices.begin(), spec.choices.end(), value.get<std::string>()) == spec.choices.end())
				fault("is not one of the allowed values");
			if (spec.max_length > 0 && value.get_ref<const std::string&>().size() > spec.max_length)
				fault(std::format("is longer than {} characters", spec.max_length));
			break;
		case value_kind::record_list:
			if (!value.is_array())
			{
				fault("must be a list of entries");
				break;
			}
			if (value.size() > spec.max_entries)
			{
				fault(std::format("has {} entries, at most {} are allowed", value.size(), spec.max_entries));
				break;
			}
			for (std::size_t i = 0; i < value.size(); ++i)
			{
				const nlohmann::json& entry = value[i];
				if (!entry.is_object())
				{
					fault(std::format("entry {} must be an object", i + 1));
					continue;
				}
				for (const record_field& field : spec.fields)
				{
					const auto found = entry.find(field.name);
					if (found == entry.end() || !found->is_number_integer())
					{
						fault(std::format("entry {} needs a whole number '{}'", i + 1, field.name));
						continue;
					}
					if (const std::string why = range_fault(found->get<double>(), field.low, field.high); !why.empty())
						fault(std::format("entry {} '{}' {}", i + 1, field.name, why));
				}
				for (auto it = entry.begin(); it != entry.end(); ++it)
				{
					const bool known = std::any_of(spec.fields.begin(), spec.fields.end(),
						[&it](const record_field& field) { return field.name == it.key(); });
					if (!known)
						fault(std::format("entry {} has the unknown field '{}'", i + 1, it.key()));
				}
			}
			break;
		}
	}

	void key_table::check_object(const nlohmann::json& object, const std::string& prefix, std::string_view source,
		std::vector<std::string>& faults, std::vector<std::string>& unknown) const
	{
		for (auto it = object.begin(); it != object.end(); ++it)
		{
			const std::string path = prefix + it.key();
			if (const key_spec* spec = find(path); spec != nullptr)
			{
				check_value(*spec, it.value(), source, faults);
			}
			else if (is_block_prefix(path))
			{
				if (!it.value().is_object())
				{
					faults.push_back(std::format("{}: '{}' must be an object (got a {})", source, path, it.value().type_name()));
					continue;
				}
				check_object(it.value(), path + path_separator, source, faults, unknown);
			}
			else if (const moved_key* moved = moved_from(path); moved != nullptr)
			{
				// a renamed key is refused in every file, so an old value never silently stops applying
				faults.push_back(std::format("{}: '{}' has moved to {}", source, path, moved->new_path));
			}
			else
			{
				unknown.push_back(std::format("{}: unknown key '{}' - nothing reads it, check the spelling and nesting",
					source, path));
			}
		}
	}

	void key_table::check(const nlohmann::json& document, std::string_view source, std::vector<std::string>& faults,
		std::vector<std::string>& unknown) const
	{
		if (!document.is_object())
		{
			faults.push_back(std::format("{}: the file must hold one object", source));
			return;
		}
		check_object(document, std::string{}, source, faults, unknown);
	}

	void key_table::overlay(nlohmann::json& base, const nlohmann::json& patch) const
	{
		if (!patch.is_object())
			return;
		// every table key is a leaf, so only the blocks above them merge
		for (const key_spec& spec : m_keys)
		{
			if (const nlohmann::json* value = value_at(patch, spec.path); value != nullptr)
				set_value(base, spec.path, *value);
		}
	}

	std::vector<key_change> key_table::diff(const nlohmann::json& before, const nlohmann::json& after) const
	{
		std::vector<key_change> changes;
		for (const key_spec& spec : m_keys)
		{
			const nlohmann::json* old_value = value_at(before, spec.path);
			const nlohmann::json* new_value = value_at(after, spec.path);
			const nlohmann::json old_json = old_value != nullptr ? *old_value : nlohmann::json{};
			const nlohmann::json new_json = new_value != nullptr ? *new_value : nlohmann::json{};
			if (old_json != new_json)
				changes.push_back(key_change{&spec, old_json, new_json});
		}
		return changes;
	}

	candidate load_candidate(const key_table& table, std::span<const std::filesystem::path> files)
	{
		candidate result;
		result.document = table.defaults();
		bool required = true;
		for (const std::filesystem::path& file : files)
		{
			const bool is_base = required;
			required = false;
			const std::string name = file.generic_string();
			std::error_code code;
			const bool exists = std::filesystem::exists(file, code);
			if (code)
			{
				result.faults.push_back(std::format("{}: cannot be checked - {}", name, code.message()));
				continue;
			}
			if (!exists)
			{
				// only a missing override is skipped
				if (is_base)
					result.faults.push_back(std::format("{}: the file is missing", name));
				continue;
			}
			// a folder, device or anything else that is not a plain file is never read
			const bool regular = std::filesystem::is_regular_file(file, code);
			const std::optional<std::string> bytes = (regular && !code) ? read_bytes(file) : std::nullopt;
			if (!bytes.has_value())
			{
				result.faults.push_back(std::format("{}: the file exists but cannot be read", name));
				continue;
			}
			result.files.push_back(name);
			if (!is_base && is_blank_text(*bytes))
			{
				result.notes.push_back(std::format("{}: the file is empty - read as {{}}", name));
				continue;
			}
			nlohmann::json parsed;
			try
			{
				// allow_exceptions=true, ignore_comments=true
				parsed = nlohmann::json::parse(*bytes, nullptr, true, true);
			}
			catch (const std::exception& error)
			{
				result.faults.push_back(std::format("{}: not valid JSON - {}", name, error.what()));
				continue;
			}
			const std::size_t faults_before = result.faults.size();
			// an unknown key in an override is a fault: the file was written by hand for this server
			std::vector<std::string> unknown;
			table.check(parsed, name, result.faults, unknown);
			auto& unknown_sink = is_base ? result.unknown : result.faults;
			unknown_sink.insert(unknown_sink.end(), unknown.begin(), unknown.end());
			if (result.faults.size() == faults_before)
				table.overlay(result.document, parsed);
		}
		return result;
	}

	bool is_blank_text(std::string_view text)
	{
		constexpr std::string_view utf8_bom = "\xEF\xBB\xBF";
		if (text.starts_with(utf8_bom))
			text.remove_prefix(utf8_bom.size());
		return text.find_first_not_of(" \t\r\n") == std::string_view::npos;
	}

	bool write_text_atomic(const std::filesystem::path& file, std::string_view text, std::string& error)
	{
		std::filesystem::path scratch_path = file;
		scratch_path += ".tmp"; // beside the target, so the rename stays on one volume
		std::error_code ignored;
		{
			std::ofstream stream(scratch_path, std::ios::binary | std::ios::trunc);
			if (!stream)
			{
				error = "cannot open " + scratch_path.generic_string();
				return false;
			}
			stream.write(text.data(), static_cast<std::streamsize>(text.size()));
			stream.close();
			if (!stream)
			{
				error = "write failed for " + scratch_path.generic_string();
				std::filesystem::remove(scratch_path, ignored);
				return false;
			}
		}
		std::error_code rename_error;
		std::filesystem::rename(scratch_path, file, rename_error);
		if (rename_error)
		{
			error = "cannot replace " + file.generic_string() + ": " + rename_error.message();
			std::filesystem::remove(scratch_path, ignored);
			return false;
		}
		return true;
	}

	std::vector<std::string> override_lines(const key_table& table, const nlohmann::json& base_document,
		const nlohmann::json& merged_document, std::string_view override_name)
	{
		std::vector<std::string> lines;
		for (const key_change& change : table.diff(base_document, merged_document))
		{
			lines.push_back(std::format("config: {} sets {} = {} (the base file says {})", override_name,
				change.spec->path, key_table::shown_value(*change.spec, change.after),
				key_table::shown_value(*change.spec, change.before)));
		}
		return lines;
	}

} // namespace hb::server::config::settings
