#include "client_common_handler.h"

#include <chrono>
#include <string_view>
#include "client.h"
#include "action/action_state.h"
#include "refusal_log.h"
#include "log.h"
#include "server_log_channels.h"
#include "time_utils.h"

using hb::log_channel;

namespace hb::server::client_common_handler
{

bool claim_spell_release(CClient* client, short magic_type)
{
	if (client == nullptr)
	{
		return false;
	}
	using claim = hb::server::action::action_state::release_claim;
	const claim verdict = client->m_action_state.take_precast(magic_type, GameClock::GetTimeMS(), client->m_map_index,
		client->m_x, client->m_y);
	if (verdict == claim::taken)
	{
		return true;
	}
	client->m_magic_pause_time = false; // no cast in progress for damage to interrupt (player_magic_admit's reset)

	std::string_view reason;
	switch (verdict)
	{
	case claim::none_pending: reason = "no_precast"; break;
	case claim::wrong_spell:  reason = "wrong_spell"; break;
	case claim::moved:        reason = "moved_since_precast"; break;
	case claim::too_early:    reason = "before_cast_time"; break;
	case claim::taken:        break;
	}
	const hb::server::refusal_log_limiter::verdict logged =
		client->m_action_state.refusal_log().note(std::chrono::steady_clock::now());
	if (logged.suppressed > 0)
	{
		hb::logger::warn<log_channel::security>("{} further spell release refusal(s) not logged for player={}",
			logged.suppressed, client->m_char_name);
	}
	if (logged.log && verdict == claim::too_early)
	{
		hb::logger::log("Spell release refused ({}): IP={} player={} magic={}",
			reason, client->m_ip_address, client->m_char_name, magic_type);
	}
	else if (logged.log)
	{
		hb::logger::warn<log_channel::security>("Spell release refused ({}): IP={} player={} magic={}",
			reason, client->m_ip_address, client->m_char_name, magic_type);
	}
	return false;
}

} // namespace hb::server::client_common_handler
