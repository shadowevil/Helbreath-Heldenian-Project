// server_text.h: The server's localization table as the client holds it, from the Localization config cache set

#pragma once

#include "localization.h"

#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>

class CGame;

namespace hb::client::server_text
{
	/// <summary>Returns the server text of a key; a key the server did not send shows as the key itself and is logged once.</summary>
	/// <tags>localization, server text, missing key</tags>
	std::string text(std::string_view key);

	/// <summary>Returns the server text of a key with its {name} placeholders replaced, by the client's one formatter (expand_placeholders).</summary>
	/// <tags>localization, server text, placeholder</tags>
	std::string format(std::string_view key, std::initializer_list<localization::value_pair> values);

	/// <summary>Returns the text of key.one when count is 1 and of key.other otherwise, with {count} and the other placeholders replaced (expand_count).</summary>
	/// <tags>localization, server text, plural, placeholder</tags>
	std::string format_count(std::string_view key, std::int64_t count, std::initializer_list<localization::value_pair> values = {});

	/// <summary>Drops every server text (a new login's set replaces it).</summary>
	/// <tags>localization, server text, login</tags>
	void clear();

	/// <summary>Reads one Localization config page into the server texts and caches it locally; returns whether the page was well formed.</summary>
	/// <tags>localization, server text, config cache, protocol</tags>
	bool cache_process_localization_config(CGame* game, char* data, uint32_t msg_size);
}
