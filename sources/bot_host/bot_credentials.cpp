// bot_credentials.cpp: secret loading, bot account names and password derivation.

#include "bot_credentials.h"
#include "log.h"
#include "util/hmac.h"
#include "game/credential_rules.h"
#include "net/bot_handshake.h"
#include <format>
#include <fstream>
#include <iterator>
#include <span>
#include <string_view>

namespace hb::bot_host
{

constexpr std::size_t secret_bytes = hb::shared::net::bot::secret_bytes;

static int hex_value(char letter)
{
	if (letter >= '0' && letter <= '9') return letter - '0';
	if (letter >= 'a' && letter <= 'f') return letter - 'a' + 10;
	if (letter >= 'A' && letter <= 'F') return letter - 'A' + 10;
	return -1;
}

static bool is_space(char letter)
{
	return letter == ' ' || letter == '\t' || letter == '\r' || letter == '\n';
}

std::shared_ptr<const bot_secret> load_bot_secret(const std::filesystem::path& file)
{
	std::ifstream in(file, std::ios::binary);
	if (!in)
	{
		hb::logger::error("Cannot read the bot secret {}: start the server once with bots.enabled to generate it", file.string());
		return nullptr;
	}
	const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

	std::string_view hex(text);
	while (!hex.empty() && is_space(hex.front())) hex.remove_prefix(1);
	while (!hex.empty() && is_space(hex.back())) hex.remove_suffix(1);

	auto secret = std::make_shared<bot_secret>();
	bool valid = hex.size() == secret_bytes * 2;
	for (std::size_t i = 0; valid && i < hex.size(); i += 2)
	{
		const int high = hex_value(hex[i]);
		const int low = hex_value(hex[i + 1]);
		valid = high >= 0 && low >= 0;
		if (valid) secret->bytes.push_back(static_cast<std::uint8_t>((high << 4) | low));
	}
	if (!valid)
	{
		// The content is not logged: a damaged file may still be mostly the secret
		hb::logger::error("The bot secret {} is not {} hex characters", file.string(), secret_bytes * 2);
		return nullptr;
	}
	return secret;
}

std::string bot_account_name(const account_settings& accounts, int number)
{
	return std::format("{}{:0{}}", accounts.prefix, number, accounts.digits);
}

std::string bot_password(const bot_secret& secret, const std::string& account_name)
{
	constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
	constexpr std::size_t length = hb::shared::credentials::max_password_length;

	// Domain-separated, so the same secret's MACs for the handshake and for passwords can never coincide
	constexpr std::string_view password_domain = "bot-password:";
	const std::string message = std::string(password_domain) + account_name;
	const auto* message_bytes = reinterpret_cast<const std::uint8_t*>(message.data());
	const auto digest = hb::shared::util::hmac_sha256(secret.bytes, std::span(message_bytes, message.size()));

	std::string password;
	password.reserve(length);
	for (std::size_t i = 0; i < length; ++i)
	{
		password.push_back(alphabet[digest[i] % alphabet.size()]);
	}
	static_assert(length <= std::tuple_size_v<hb::shared::util::sha256_digest>);
	return password;
}

} // namespace hb::bot_host
