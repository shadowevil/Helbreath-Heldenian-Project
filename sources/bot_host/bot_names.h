// bot_names.h: bot-names.json, the character names bots are created with (d-154).

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

/// <summary>How many names bot-names.json holds when it is generated (d-154).</summary>
inline constexpr std::size_t generated_name_count = 1000;

/// <summary>Whether a bot character name is acceptable: 4 to 10 ASCII letters, the first a capital.</summary>
/// <tags>bot names, character name, validation</tags>
/// <remarks>Stricter than the server's creation rule (letters and digits, 1 to 10), so every such name passes it.</remarks>
bool is_valid_bot_name(std::string_view name);

/// <summary>The default names: generated_name_count distinct pronounceable names from fixed syllable tables.</summary>
/// <tags>bot names, generation, deterministic</tags>
/// <remarks>Deterministic: the same list on every platform and run. Distinct ignoring case, since the server compares names that way.</remarks>
std::vector<std::string> generate_bot_names();

/// <summary>Reads bot-names.json from the config folder, writing the generated list first when it does not exist.</summary>
/// <tags>bot names, config, first run</tags>
/// <remarks>An existing file is never rewritten. Invalid and repeated names are skipped with a warning; nullopt when the file cannot be read or holds no usable name.</remarks>
std::optional<std::vector<std::string>> load_or_create_names(const std::filesystem::path& config_dir);

} // namespace hb::bot_host
