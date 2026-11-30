#include "random_util.h"
#include <cstdlib>

namespace hb::server::random_util
{

uint32_t dice(uint32_t iThrow, uint32_t range)
{
	uint32_t ret;

	if (range <= 0) return 0;
	ret = 0;
	for (uint32_t i = 1; i <= iThrow; i++) {
		ret += (rand() % range) + 1;
	}
	return ret;
}

} // namespace hb::server::random_util
