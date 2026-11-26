#pragma once

#include "json.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The commented-JSON configuration machinery (HH-0145, after Helbreath-SDL's shared/util/config): a table with one
// row per key is the source of the defaults, the type and range checks, the template's comments and the reload diff.
// Nested in `settings` so its names stay out of files that use `hb::server::config` for the capacity constants.
namespace hb::server::config::settings
{
	// What a key's value must be.
	enum class value_kind : std::uint8_t
	{
		boolean,
		integer,
		number,      // an integer is accepted
		text,        // `choices`, when set, are the only values allowed
		record_list, // an array of objects, each with exactly the integer `fields`
	};

	// What a change to a key does on a running server.
	enum class reload_class : std::uint8_t
	{
		live,    // applied by `reload config`
		restart, // read once at boot; a reload logs the change as needing a restart
	};

	// No lower or upper limit on a value.
	inline constexpr double no_bound = 1.0e300;

	// One integer field of a record_list entry.
	struct record_field
	{
		std::string name;
		double low = -no_bound; // inclusive
		double high = no_bound;
	};

	struct key_spec
	{
		std::string path; // dotted, from the file's root ("timing.autosave_ms")
		value_kind kind = value_kind::integer;
		nlohmann::json fallback; // the default
		double low = -no_bound;  // inclusive bounds of a number
		double high = no_bound;
		std::string unit; // "ms", "minutes"; empty when the description says it
		reload_class reload = reload_class::live;
		std::string description;              // one line
		std::vector<std::string> choices;     // text: the allowed values (empty = any)
		std::size_t max_length = 0;           // text: the most bytes allowed (0 = any)
		std::vector<record_field> fields;     // record_list: the fields of every entry
		std::size_t max_entries = 0;          // record_list: the most entries allowed
		bool secret = false;                  // a credential: its value is never logged
	};

	// A one-line comment above an object in the written template.
	struct block_note
	{
		std::string path;
		std::string text;
	};

	// A key that was renamed or moved: a file still using the old path (or anything under it) is refused, naming
	// the new home.
	struct moved_key
	{
		std::string old_path;
		std::string new_path; // as the message shows it, quotes included ("'events.raid_schedule'")
	};

	// One key whose value differs between two documents.
	struct key_change
	{
		const key_spec* spec = nullptr;
		nlohmann::json before;
		nlohmann::json after;
	};

	class key_table
	{
	public:
		key_table(std::vector<key_spec> keys, std::vector<block_note> notes, std::vector<moved_key> moved = {});
		// The tree points into the key list, so a table is built once and never copied.
		key_table(const key_table&) = delete;
		key_table& operator=(const key_table&) = delete;

		[[nodiscard]] const std::vector<key_spec>& keys() const { return m_keys; }
		[[nodiscard]] const key_spec* find(std::string_view path) const;

		// Every key at its default, nested.
		[[nodiscard]] nlohmann::json defaults() const;
		// The defaults as a file: `header` lines first, then each key under a // comment giving what it is, its unit,
		// range and reload class.
		[[nodiscard]] std::string commented_template(std::span<const std::string> header) const;

		// Checks one file's content: a fault per wrong type or out-of-range value, a note per key nothing reads.
		void check(const nlohmann::json& document, std::string_view source, std::vector<std::string>& faults,
			std::vector<std::string>& unknown) const;
		// Lays `patch` over `base`: objects merge, a table key's value replaces whole.
		void overlay(nlohmann::json& base, const nlohmann::json& patch) const;
		// The table keys whose value differs, in table order.
		[[nodiscard]] std::vector<key_change> diff(const nlohmann::json& before, const nlohmann::json& after) const;

		// The value at a dotted path; nullptr when absent.
		[[nodiscard]] static const nlohmann::json* value_at(const nlohmann::json& document, std::string_view path);
		static void set_value(nlohmann::json& document, std::string_view path, const nlohmann::json& value);
		// A value as a log line may show it: "<redacted>" for a secret key, else its JSON.
		[[nodiscard]] static std::string shown_value(const key_spec& spec, const nlohmann::json& value);
		// "[live]" or "[needs a restart]".
		[[nodiscard]] static std::string_view reload_tag(const key_spec& spec);

	private:
		struct node
		{
			std::string name;
			std::string path;
			const key_spec* spec = nullptr;
			std::vector<node> children;
		};

		[[nodiscard]] bool is_block_prefix(std::string_view path) const;
		void check_value(const key_spec& spec, const nlohmann::json& value, std::string_view source,
			std::vector<std::string>& faults) const;
		void check_object(const nlohmann::json& object, const std::string& prefix, std::string_view source,
			std::vector<std::string>& faults, std::vector<std::string>& unknown) const;
		[[nodiscard]] const std::string* note_of(std::string_view path) const;
		[[nodiscard]] const moved_key* moved_from(std::string_view path) const;
		void write_node(const node& item, int depth, bool last, std::string& out) const;

		std::vector<key_spec> m_keys;
		std::vector<block_note> m_notes;
		std::vector<moved_key> m_moved;
		node m_root; // the keys as the file nests them, in table order
	};

	// One load of the config files. `faults` empty means the document is safe to use.
	struct candidate
	{
		nlohmann::json document;          // defaults overlaid by every file read
		std::vector<std::string> faults;  // any one refuses the whole candidate
		std::vector<std::string> unknown; // base-file keys nothing reads, named with their file (warnings)
		std::vector<std::string> notes;   // worth a log line, never a fault (an empty override)
		std::vector<std::string> files;   // the files that were read, in order
	};

	// Reads `files` in order over the table's defaults. The first is the base file and must exist; a later one (a
	// local override) is skipped only when it does not exist, is read as {} when empty or whitespace, and is refused
	// for an unknown key. A file that exists but cannot be read is a fault. Never writes, and never falls back to a
	// default on a fault.
	[[nodiscard]] candidate load_candidate(const key_table& table, std::span<const std::filesystem::path> files);

	// True for text that is empty or only whitespace, after an optional UTF-8 byte order mark.
	[[nodiscard]] bool is_blank_text(std::string_view text);

	// Writes `text` to `file` through a scratch file and a rename, so a failed write never leaves half a file.
	[[nodiscard]] bool write_text_atomic(const std::filesystem::path& file, std::string_view text, std::string& error);

	// One line per key the override changes over the base document, a secret key's values redacted.
	[[nodiscard]] std::vector<std::string> override_lines(const key_table& table, const nlohmann::json& base_document,
		const nlohmann::json& merged_document, std::string_view override_name);

} // namespace hb::server::config::settings
