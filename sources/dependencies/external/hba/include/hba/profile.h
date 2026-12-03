#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

// Diagnostic phase timing for the library's open, read and save paths (HBA-0036): where the wall
// time of a call went (file reads, decrypt, decompress, content hash, a save's check of the blobs it
// copies, compress, encrypt, write, flush to the device, the re-read proof, the swap). Off by default, and then it costs one
// atomic load per phase. The totals are process-wide and add up across threads, so with parallel
// reads they are CPU-style sums, not wall time. The exception is "verify": a save checks the blobs
// it copies on several threads and reports that as one phase, its wall time, with the reads and
// decodes inside it not counted under their own names. hbacli prints the totals with --profile.

namespace hb::hba
{

struct phase_time
{
	std::string_view name;       // "read", "decrypt", "decompress", "hash", "verify", "compress",
	                             // "encrypt", "assemble", "write", "flush", "reread", "swap"
	double milliseconds = 0;     // time spent inside the phase
	std::uint64_t bytes = 0;     // bytes the phase handled
	std::uint64_t calls = 0;     // times the phase ran
};

// Turns the timers on or off. Turning them on clears the totals.
void set_phase_timing(bool enabled);

// The totals since the timers were turned on, one row per phase, in pipeline order (phases that
// never ran included, with zeros).
[[nodiscard]] std::vector<phase_time> phase_times();

} // namespace hb::hba
