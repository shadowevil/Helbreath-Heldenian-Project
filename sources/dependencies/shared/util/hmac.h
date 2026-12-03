#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace hb::shared::util
{
	inline constexpr std::size_t sha256_digest_bytes = 32;
	using sha256_digest = std::array<std::uint8_t, sha256_digest_bytes>;

	/// <summary>Raw (binary) SHA-256 of a byte buffer. sha256.h's sha256() returns the same digest as hex.</summary>
	/// <tags>sha256, checksum, binary digest</tags>
	[[nodiscard]] sha256_digest sha256_bytes(std::span<const std::uint8_t> data);

	/// <summary>HMAC-SHA256 (RFC 2104).</summary>
	/// <tags>build proof, login gate</tags>
	/// <remarks>A key longer than the 64-byte block is hashed first, as the RFC requires.</remarks>
	[[nodiscard]] sha256_digest hmac_sha256(std::span<const std::uint8_t> key, std::span<const std::uint8_t> data);

} // namespace hb::shared::util
