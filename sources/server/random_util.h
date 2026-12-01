#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace hb::server::random_util
{

/// <summary>A stream of random numbers (ChaCha20, RFC 8439) that cannot be foretold from the numbers already seen.</summary>
/// <remarks>The same key gives the same numbers on every platform and compiler.</remarks>
/// <tags>random, generator</tags>
class generator
{
public:
	using key_words = std::array<std::uint32_t, 8>;

	explicit generator(const key_words& key);

	/// <summary>The next 32 random bits.</summary>
	std::uint32_t next();

	/// <summary>A number from 0 to range - 1, each equally likely; 0 when range is 0.</summary>
	std::uint32_t below(std::uint32_t range);

private:
	void refill();

	std::array<std::uint32_t, 16> m_state;
	std::array<std::uint32_t, 16> m_block;
	std::size_t m_used;
};

/// <summary>Sums throw rolls of a die numbered 1 to range, each side equally likely; 0 when range is 0 or negative.</summary>
/// <tags>random, probability, damage roll</tags>
uint32_t dice(uint32_t iThrow, uint32_t range);

/// <summary>A number from 0 to range - 1, each equally likely; 0 when range is 0, and a negative range counts as its size.</summary>
/// <tags>random, probability</tags>
int below(int range);

} // namespace hb::server::random_util
