#pragma once

#include <string>
#include <cstddef>

namespace hb::shared::util {

/// <summary>Compute SHA256 hash of a byte buffer.</summary>
/// <tags>checksum, hash, hex digest</tags>
/// <remarks>Returns lowercase hex string (64 chars).</remarks>
std::string sha256(const void* data, std::size_t length);

/// <summary>Compute SHA256 hash of a file.</summary>
/// <tags>file integrity, checksum, hash</tags>
/// <remarks>Returns lowercase hex string. Empty on failure.</remarks>
std::string sha256_file(const char* file_path);

} // namespace hb::shared::util
