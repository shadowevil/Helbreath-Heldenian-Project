#pragma once

#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Explicit little-endian byte IO. The .hba format is a written spec (docs/hba/spec.md),
// not a serialized struct: every field crosses the boundary through these helpers so the
// C++ and C# implementations agree byte-for-byte regardless of compiler packing or host
// endianness. Reads are bounds-checked and throw on malformed input.

namespace hb::hba
{

class byte_writer
{
public:
	void put_u8(std::uint8_t value) { m_buffer.push_back(value); }

	void put_u16(std::uint16_t value)
	{
		m_buffer.push_back(static_cast<std::uint8_t>(value & 0xFF));
		m_buffer.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
	}

	void put_i16(std::int16_t value) { put_u16(static_cast<std::uint16_t>(value)); }

	void put_u32(std::uint32_t value)
	{
		for (int shift = 0; shift < 32; shift += 8)
		{
			m_buffer.push_back(static_cast<std::uint8_t>((value >> shift) & 0xFF));
		}
	}

	void put_u64(std::uint64_t value)
	{
		for (int shift = 0; shift < 64; shift += 8)
		{
			m_buffer.push_back(static_cast<std::uint8_t>((value >> shift) & 0xFF));
		}
	}

	void put_bytes(std::span<const std::uint8_t> bytes)
	{
		m_buffer.insert(m_buffer.end(), bytes.begin(), bytes.end());
	}

	void put_text(std::string_view text)
	{
		m_buffer.insert(m_buffer.end(), text.begin(), text.end());
	}

	// Appends zero bytes until the buffer length is a multiple of alignment.
	void pad_to(std::size_t alignment)
	{
		while (m_buffer.size() % alignment != 0)
		{
			m_buffer.push_back(0);
		}
	}

	// Appends zero bytes until the buffer length reaches target (target must be >= size()).
	void pad_until(std::size_t target)
	{
		if (target < m_buffer.size())
		{
			throw std::runtime_error("byte_writer::pad_until target is behind the cursor");
		}
		m_buffer.resize(target, 0);
	}

	[[nodiscard]] std::size_t size() const { return m_buffer.size(); }
	[[nodiscard]] const std::vector<std::uint8_t>& data() const { return m_buffer; }
	[[nodiscard]] std::vector<std::uint8_t>& data() { return m_buffer; }

private:
	std::vector<std::uint8_t> m_buffer;
};

class byte_reader
{
public:
	explicit byte_reader(std::span<const std::uint8_t> bytes) : m_bytes(bytes) {}

	[[nodiscard]] std::size_t position() const { return m_position; }
	[[nodiscard]] std::size_t remaining() const { return m_bytes.size() - m_position; }

	void seek(std::size_t position)
	{
		if (position > m_bytes.size())
		{
			throw std::runtime_error("byte_reader::seek past end of buffer");
		}
		m_position = position;
	}

	void skip(std::size_t count) { seek(m_position + count); }

	[[nodiscard]] std::uint8_t get_u8() { return take(1)[0]; }

	[[nodiscard]] std::uint16_t get_u16()
	{
		const auto bytes = take(2);
		return static_cast<std::uint16_t>(bytes[0] | (static_cast<std::uint16_t>(bytes[1]) << 8));
	}

	[[nodiscard]] std::int16_t get_i16() { return static_cast<std::int16_t>(get_u16()); }

	[[nodiscard]] std::uint32_t get_u32()
	{
		const auto bytes = take(4);
		std::uint32_t value = 0;
		for (int i = 0; i < 4; ++i)
		{
			value |= static_cast<std::uint32_t>(bytes[i]) << (i * 8);
		}
		return value;
	}

	[[nodiscard]] std::uint64_t get_u64()
	{
		const auto bytes = take(8);
		std::uint64_t value = 0;
		for (int i = 0; i < 8; ++i)
		{
			value |= static_cast<std::uint64_t>(bytes[i]) << (i * 8);
		}
		return value;
	}

	[[nodiscard]] std::span<const std::uint8_t> get_bytes(std::size_t count) { return take(count); }

	[[nodiscard]] std::string get_text(std::size_t count)
	{
		const auto bytes = take(count);
		return std::string(bytes.begin(), bytes.end());
	}

private:
	[[nodiscard]] std::span<const std::uint8_t> take(std::size_t count)
	{
		if (count > remaining())
		{
			throw std::runtime_error("byte_reader: read past end of buffer (truncated archive)");
		}
		const auto slice = m_bytes.subspan(m_position, count);
		m_position += count;
		return slice;
	}

	std::span<const std::uint8_t> m_bytes;
	std::size_t m_position = 0;
};

} // namespace hb::hba
