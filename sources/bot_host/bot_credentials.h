// bot_credentials.h: the shared secret, bot account names (d-148) and their derived passwords.

#pragma once

#include "bot_config.h"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace hb::bot_host
{

/// <summary>The secret the server generated into bot_secret.key (d-152); never printed, logged or written.</summary>
/// <tags>secret, handshake, password</tags>
struct bot_secret
{
	std::vector<std::uint8_t> bytes;
};

/// <summary>Reads the shared secret the server wrote; null (logged, without its content) when it is missing or unreadable.</summary>
/// <tags>secret, key file</tags>
/// <remarks>The bot host never creates the file: the server does on its first start with bots enabled (HH-0651). It holds 64 hex characters (32 bytes); surrounding whitespace is ignored.</remarks>
std::shared_ptr<const bot_secret> load_bot_secret(const std::filesystem::path& file);

/// <summary>The account name of bot number n: the prefix and n zero-padded to the configured digits, e.g. bot-000001.</summary>
/// <tags>accounts, account name</tags>
std::string bot_account_name(const account_settings& accounts, int number);

/// <summary>The password of a bot account: HMAC-SHA256(secret, "bot-password:" + account name) encoded as 10 letters and digits.</summary>
/// <tags>accounts, password, hmac</tags>
/// <remarks>Valid under the creation rule (8 to 10 printable characters). Never logged.</remarks>
std::string bot_password(const bot_secret& secret, const std::string& account_name);

} // namespace hb::bot_host
