#include "number_format.h"
#include "global_def.h"

#include <cstdint>
#include <format>
#include <string>

namespace hb::client
{
	std::string format_comma_number(uint64_t value)
	{
		auto numStr = std::format("{}", value);
#ifdef DEF_COMMA_GOLD
		std::string result;
		int len = static_cast<int>(numStr.length());
		for (int i = 0; i < len; i++)
		{
			if (i > 0 && (len - i) % 3 == 0)
				result += ',';
			result += numStr[i];
		}
		return result;
#else
		return numStr;
#endif
	}
}
