#include "random_util.h"
#include <bit>
#include <limits>
#include <random>

namespace hb::server::random_util
{

static void quarter_round(std::uint32_t& a, std::uint32_t& b, std::uint32_t& c, std::uint32_t& d)
{
	a += b; d = std::rotl(d ^ a, 16);
	c += d; b = std::rotl(b ^ c, 12);
	a += b; d = std::rotl(d ^ a, 8);
	c += d; b = std::rotl(b ^ c, 7);
}

generator::generator(const key_words& key)
	: m_state{0x61707865, 0x3320646e, 0x79622d32, 0x6b206574,
		key[0], key[1], key[2], key[3], key[4], key[5], key[6], key[7], 0, 0, 0, 0}
	, m_block{}
	, m_used(m_block.size())
{
}

void generator::refill()
{
	m_block = m_state;
	auto& x = m_block;
	for (int round = 0; round < 10; ++round) {
		quarter_round(x[0], x[4], x[8], x[12]);
		quarter_round(x[1], x[5], x[9], x[13]);
		quarter_round(x[2], x[6], x[10], x[14]);
		quarter_round(x[3], x[7], x[11], x[15]);
		quarter_round(x[0], x[5], x[10], x[15]);
		quarter_round(x[1], x[6], x[11], x[12]);
		quarter_round(x[2], x[7], x[8], x[13]);
		quarter_round(x[3], x[4], x[9], x[14]);
	}
	for (std::size_t i = 0; i < x.size(); ++i) {
		x[i] += m_state[i];
	}
	m_used = 0;
	if (++m_state[12] == 0) ++m_state[13];
}

std::uint32_t generator::next()
{
	if (m_used == m_block.size()) refill();
	return m_block[m_used++];
}

std::uint32_t generator::below(std::uint32_t range)
{
	// the upper half of the product is the roll; the 2^32 % range lowest products are rolled again, so no side gets more than another
	std::uint64_t product = std::uint64_t{next()} * range;
	if (static_cast<std::uint32_t>(product) < range) {
		const std::uint32_t uneven = (std::uint32_t{0} - range) % range;
		while (static_cast<std::uint32_t>(product) < uneven) {
			product = std::uint64_t{next()} * range;
		}
	}
	return static_cast<std::uint32_t>(product >> 32);
}

/// <summary>The calling thread's generator, keyed once from the operating system.</summary>
static generator& engine()
{
	thread_local generator instance = [] {
		std::random_device source;
		generator::key_words key{};
		for (auto& word : key) {
			word = source();
		}
		return generator(key);
	}();
	return instance;
}

uint32_t dice(uint32_t iThrow, uint32_t range)
{
	if (range == 0 || range > static_cast<uint32_t>(std::numeric_limits<int>::max())) return 0;

	generator& rolls = engine();
	uint32_t ret = 0;
	for (uint32_t i = 1; i <= iThrow; i++) {
		ret += rolls.below(range) + 1;
	}
	return ret;
}

int below(int range)
{
	const auto size = static_cast<std::uint32_t>(range);
	return static_cast<int>(engine().below(range < 0 ? 0u - size : size));
}

} // namespace hb::server::random_util
