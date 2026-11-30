// number_format.h: Numbers as the text the client shows

#pragma once

#include <cstdint>
#include <string>

namespace hb::client
{
	/// <summary>Returns a number with a comma every three digits (DEF_COMMA_GOLD), or plain without it.</summary>
	/// <tags>number, format, comma, gold, experience</tags>
	std::string format_comma_number(uint64_t value);
}
