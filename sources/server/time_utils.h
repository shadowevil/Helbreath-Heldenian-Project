#pragma once
#include <algorithm>
#include <chrono>
#include <ctime>
#include <cstdio>
#include <format>
#include <string>

namespace hb::time {

struct local_time
{
	int year, month, day, hour, minute, second, day_of_week;

	static local_time now()
	{
		auto tp = std::chrono::system_clock::now();
		std::time_t t = std::chrono::system_clock::to_time_t(tp);
		std::tm tm{};
#ifdef _WIN32
		localtime_s(&tm, &t);
#else
		localtime_r(&t, &tm);
#endif
		return { tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
		         tm.tm_hour, tm.tm_min, tm.tm_sec, tm.tm_wday };
	}
};

/// <summary>Writes the time as "YYYY-MM-DD hh:mm:ss"; each field is reduced modulo its width so the text is always 19 characters.</summary>
inline std::string format_timestamp(const local_time& lt)
{
	return std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}",
		lt.year % 10000, lt.month % 100, lt.day % 100,
		lt.hour % 100, lt.minute % 100, lt.second % 100);
}

/// <summary>The same text copied into a char buffer, truncated to fit.</summary>
inline void format_timestamp(const local_time& lt, char* buf, size_t size)
{
	if (size == 0)
		return;
	const std::string text = format_timestamp(lt);
	const size_t count = (std::min)(text.size(), size - 1);
	std::copy_n(text.data(), count, buf);
	buf[count] = '\0';
}

} // namespace hb::time
