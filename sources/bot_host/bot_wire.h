// bot_wire.h: small helpers for the player protocol's wire structs, shared by the session, the character parser and --brain-check.

#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

/// <summary>The text of a fixed wire field, up to its first NUL.</summary>
template <std::size_t field_size>
std::string read_fixed(const char (&field)[field_size])
{
	return std::string(field, std::find(field, field + field_size, '\0'));
}

/// <summary>Copies text into a fixed wire field, cut to leave its terminating NUL.</summary>
template <std::size_t field_size>
void write_fixed(char (&field)[field_size], std::string_view text)
{
	const std::size_t count = std::min(text.size(), field_size - 1);
	std::copy_n(text.data(), count, field);
	field[count] = '\0';
}

/// <summary>A wire struct's bytes, ready to send or to feed a parser.</summary>
template <typename packet_type>
std::vector<char> packet_bytes(const packet_type& packet)
{
	const char* bytes = reinterpret_cast<const char*>(&packet);
	return std::vector<char>(bytes, bytes + sizeof(packet));
}

} // namespace hb::bot_host
