// login_result.h: what the login-result overlay shows and where it returns to

#pragma once

#include <cstdint>

namespace hb::client
{
	/// <summary>The screen the login-result overlay returns to when it is dismissed.</summary>
	/// <tags>login result, overlay, return destination</tags>
	namespace login_return
	{
		enum type : uint8_t
		{
			main_menu,
			create_account,
			create_character,
			select_character,
			change_password,
		};
	}

	/// <summary>The headline and body of the login-result overlay.</summary>
	/// <tags>login result, overlay, message</tags>
	namespace login_message
	{
		enum type : uint8_t
		{
			wrong_password,
			no_such_account,
			game_server_unreachable,
			account_created,
			account_failed,
			character_created,
			character_failed,
			character_deleted,
			password_changed,
			password_change_failed,
			world_server_full,
			request_refused, // a delete or enter-game request refused with PasswordMismatch, whatever the cause
		};
	}

	/// <summary>One login-result overlay request: the screen to return to, the message, and the server's login_fail_reason (0 for none).</summary>
	/// <tags>login result, overlay, login_fail_reason</tags>
	struct login_result
	{
		login_return::type return_to = login_return::main_menu;
		login_message::type message = login_message::wrong_password;
		uint8_t reason = 0;
	};
}
