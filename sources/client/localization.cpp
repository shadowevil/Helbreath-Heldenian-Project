#include "localization.h"

#include "json.hpp"
#include "log.h"

#include <algorithm>
#include <stdexcept>

namespace hb::client
{

localization& localization::get()
{
	static localization instance;
	return instance;
}

void localization::load(std::string_view jsonl)
{
	std::map<std::string, std::string, std::less<>> entries;
	std::size_t line_number = 0;
	std::size_t pos = 0;
	while (pos < jsonl.size())
	{
		const std::size_t end = (std::min)(jsonl.find('\n', pos), jsonl.size());
		std::string_view line = jsonl.substr(pos, end - pos);
		pos = end + 1;
		line_number++;
		if (!line.empty() && line.back() == '\r')
		{
			line.remove_suffix(1);
		}
		if (line.empty())
		{
			continue;
		}

		const std::string where = "localization line " + std::to_string(line_number) + ": ";
		nlohmann::json entry;
		try
		{
			entry = nlohmann::json::parse(line);
		}
		catch (const nlohmann::json::exception& e)
		{
			throw std::runtime_error(where + e.what());
		}
		const auto key = entry.find("key");
		const auto value = entry.find("enUS");
		if (!entry.is_object() || key == entry.end() || !key->is_string() || value == entry.end() || !value->is_string())
		{
			throw std::runtime_error(where + "needs a string \"key\" and a string \"enUS\"");
		}
		if (!entries.emplace(key->get<std::string>(), value->get<std::string>()).second)
		{
			throw std::runtime_error(where + "duplicate key " + key->get<std::string>());
		}
	}

	m_entries = std::move(entries);
	const std::lock_guard lock(m_missing_mutex);
	m_missing.clear();
}

const std::string& localization::text(std::string_view key) const
{
	if (const auto found = m_entries.find(key); found != m_entries.end())
	{
		return found->second;
	}
	const std::lock_guard lock(m_missing_mutex);
	const auto [missing, added] = m_missing.emplace(key);
	if (added)
	{
		hb::logger::warn("localization key missing: {}", *missing);
	}
	return *missing;
}

std::string localization::format(std::string_view key, std::initializer_list<value_pair> values) const
{
	return expand_placeholders(text(key), std::span<const value_pair>(values.begin(), values.size()));
}

std::string localization::count(std::string_view key, std::int64_t n, std::initializer_list<value_pair> values) const
{
	return expand_count(text(count_key(key, n)), n, std::span<const value_pair>(values.begin(), values.size()));
}

std::string count_key(std::string_view key, std::int64_t n)
{
	return std::string(key) + (n == 1 ? ".one" : ".other");
}

std::string expand_count(std::string_view pattern, std::int64_t n, std::span<const localization::value_pair> values)
{
	const std::string number = std::to_string(n);
	std::vector<localization::value_pair> all(values.begin(), values.end());
	all.emplace_back("count", number);
	return expand_placeholders(pattern, all);
}

std::string expand_placeholders(std::string_view pattern, std::span<const localization::value_pair> values)
{
	std::string out;
	out.reserve(pattern.size());
	std::size_t i = 0;
	while (i < pattern.size())
	{
		const char c = pattern[i];
		if ((c == '{' || c == '}') && i + 1 < pattern.size() && pattern[i + 1] == c)
		{
			out.push_back(c);
			i += 2;
			continue;
		}
		const std::size_t close = c == '{' ? pattern.find('}', i + 1) : std::string_view::npos;
		if (close == std::string_view::npos)
		{
			out.push_back(c);
			i++;
			continue;
		}
		const std::string_view name = pattern.substr(i + 1, close - i - 1);
		bool known = false;
		for (const localization::value_pair& value : values)
		{
			if (value.first == name)
			{
				out.append(value.second);
				known = true;
				break;
			}
		}
		if (!known)
		{
			out.append(pattern.substr(i, close - i + 1));
		}
		i = close + 1;
	}
	return out;
}

std::vector<std::string_view> split_lines(std::string_view text)
{
	std::vector<std::string_view> lines;
	std::size_t pos = 0;
	while (true)
	{
		const std::size_t end = text.find('\n', pos);
		if (end == std::string_view::npos)
		{
			lines.push_back(text.substr(pos));
			return lines;
		}
		lines.push_back(text.substr(pos, end - pos));
		pos = end + 1;
	}
}

}
