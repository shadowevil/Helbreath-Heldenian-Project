#pragma once

#include <cstdint>
#include <initializer_list>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hb::client
{

/// <summary>The client's own player-facing text, reached by dotted snake_case keys, locale enUS.</summary>
/// <tags>localization, text, keys, startup</tags>
/// <remarks>Loaded once from general/localization/client.jsonl (one {"key": ..., "enUS": ...} object per line).
/// A missing key shows the key itself and is logged once. Placeholders are named, {name}; a substituted value is never re-scanned.</remarks>
class localization
{
public:
	/// <summary>A named placeholder and the text that replaces it.</summary>
	using value_pair = std::pair<std::string_view, std::string_view>;

	static localization& get();

	/// <summary>Parses every line of a JSONL text, replacing the loaded entries.</summary>
	/// <remarks>Throws std::runtime_error naming the line for a malformed line, a missing key or enUS, or a duplicate key.</remarks>
	void load(std::string_view jsonl);

	/// <summary>The text of a key; a missing key returns the key itself and logs one warning for it.</summary>
	const std::string& text(std::string_view key) const;

	/// <summary>The text of a key with its {name} placeholders replaced.</summary>
	/// <remarks>One pass, left to right. A value is never re-scanned; {{ and }} are literal braces; an unknown placeholder stays as written.</remarks>
	std::string format(std::string_view key, std::initializer_list<value_pair> values) const;

	/// <summary>The sentence for a count: key.one when n is 1, else key.other, with {count} set to n.</summary>
	std::string count(std::string_view key, std::int64_t n, std::initializer_list<value_pair> values = {}) const;

private:
	std::map<std::string, std::string, std::less<>> m_entries;
	mutable std::set<std::string, std::less<>> m_missing;
	mutable std::mutex m_missing_mutex;
};

/// <summary>Replaces the {name} placeholders of a text: the one formatter of the client's and the server's text tables.</summary>
/// <remarks>One pass, left to right. A value is never re-scanned; {{ and }} are literal braces; the first value of a name is used; an unknown placeholder stays as written.</remarks>
std::string expand_placeholders(std::string_view pattern, std::span<const localization::value_pair> values);

/// <summary>The key of a count's sentence: key.one when n is 1, else key.other.</summary>
std::string count_key(std::string_view key, std::int64_t n);

/// <summary>Expands a count's sentence (the text of count_key): {count} is n, then the other values.</summary>
std::string expand_count(std::string_view pattern, std::int64_t n, std::span<const localization::value_pair> values);

/// <summary>The text of a key (localization::text).</summary>
inline const std::string& tr(std::string_view key)
{
	return localization::get().text(key);
}

/// <summary>The text of a key with named values substituted (localization::format).</summary>
inline std::string tr(std::string_view key, std::initializer_list<localization::value_pair> values)
{
	return localization::get().format(key, values);
}

/// <summary>Splits a text at its line breaks; the views point into the argument.</summary>
std::vector<std::string_view> split_lines(std::string_view text);

}
