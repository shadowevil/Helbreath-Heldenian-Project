#pragma once

#include <cstdint>

namespace hb::server::random_util
{

/// <summary>Sums throw rolls of a die numbered 1 to range; 0 when range is 0.</summary>
/// <tags>random, probability, damage roll</tags>
uint32_t dice(uint32_t iThrow, uint32_t range);

} // namespace hb::server::random_util
