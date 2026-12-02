#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

// xxHash3 wrappers used by the .hba format (spec sec 4):
//   name_hash    = XXH3-64  of the path bytes  -> hash-table bucket
//   content_hash = XXH3-128 of the raw payload -> dedup key + corruption check
// The 128-bit digest is canonicalized to 16 bytes as [low64 little-endian][high64 little-
// endian] so the C# side (System.IO.Hashing.XxHash128) can produce the identical bytes.
// Seed is 0 everywhere.

namespace hb::hba
{

using content_digest = std::array<std::uint8_t, 16>;

[[nodiscard]] std::uint64_t hash_name(std::string_view path);
[[nodiscard]] std::uint64_t hash_name(std::span<const std::uint8_t> bytes);

[[nodiscard]] content_digest hash_content(std::span<const std::uint8_t> bytes);

} // namespace hb::hba
