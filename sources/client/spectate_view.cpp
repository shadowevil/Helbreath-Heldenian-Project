#include "spectate_view.h"
#include "game.h"
#include "player.h"
#include "chat_manager.h"
#include "dialog_box_manager.h"
#include "dialog_box_ids.h"
#include "dialog_box_party.h"
#include "effect_manager.h"
#include "floating_text_manager.h"
#include "inventory_manager.h"
#include "screen_on_game.h"
#include "entity_updates.h"
#include "event_list_manager.h"
#include "fixed_text.h"
#include "localization.h"
#include "net_messages.h"
#include "object_id_range.h"
#include "packet/shared_packets.h"
#include "game/action/action_def.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <string>
#include <vector>

using namespace hb::shared::net;

namespace hb::client::spectate
{
	/// <summary>The spectate this client is in, if any.</summary>
	struct spectate_state
	{
		static spectate_state& get()
		{
			static spectate_state instance;
			return instance;
		}

		bool active = false;
		watched_player player;
		std::string own_name;                 // the GM's own name, put back when the spectate ends
		int own_party_status = 0;             // the GM's own party state (its member list comes from the server)
		std::vector<std::string> own_whispers; // the GM's own whisper targets, most recent first
		int own_whisper_index = 0;
	};

	/// <summary>Keeps the GM's own party state and whisper targets as the spectate begins, for restore_own_state.</summary>
	static void save_own_state(CGame* game, spectate_state& state)
	{
		if (const Screen_OnGame* on_game = game->on_game()) state.own_party_status = on_game->m_party_status;
		const ChatManager& chat = ChatManager::get();
		state.own_whispers.clear();
		for (int i = 0; const std::string* name = chat.get_whisper_target_name(i); i++)
			state.own_whispers.push_back(*name);
		state.own_whisper_index = chat.get_whisper_index();
	}

	/// <summary>Puts the GM's own party state and whisper targets back as the spectate ends (the server then sends its
	/// party member list, or clears it).</summary>
	static void restore_own_state(CGame* game, const spectate_state& state)
	{
		if (Screen_OnGame* on_game = game->on_game()) on_game->m_party_status = state.own_party_status;
		ChatManager& chat = ChatManager::get();
		for (auto name = state.own_whispers.rbegin(); name != state.own_whispers.rend(); ++name)
			chat.add_whisper_target(*name);
		chat.set_whisper_index(state.own_whisper_index);
	}

	/// <summary>Stops whatever the local controller was doing, so nothing it held runs on the watched player or after.</summary>
	static void stop_controls(CGame* game)
	{
		CPlayer& player = *game->m_player;
		player.m_Controller.set_command(hb::shared::action::Type::stop);
		player.m_Controller.action().reset();
		player.clear_pending_knockback();
		player.m_damage_move = 0;
	}

	/// <summary>The dialogs bound to the player "me" was: its trades, shops, NPC talks, bank, party and pending
	/// prompts. Closed on every begin and end, so nothing of one player lingers into the next view.</summary>
	static constexpr std::array<DialogBoxId::Type, 27> bound_dialogs = {
		DialogBoxId::ItemDropConfirm, DialogBoxId::GuildMenu, DialogBoxId::GuildOperation, DialogBoxId::SaleMenu,
		DialogBoxId::LevelUpSetting, DialogBoxId::CityHallMenu, DialogBoxId::Bank, DialogBoxId::MagicShop,
		DialogBoxId::ItemDropExternal, DialogBoxId::NpcActionQuery, DialogBoxId::NpcTalk, DialogBoxId::SellOrRepair,
		DialogBoxId::Fishing, DialogBoxId::Manufacture, DialogBoxId::Exchange, DialogBoxId::Quest, DialogBoxId::SellList,
		DialogBoxId::Party, DialogBoxId::CrusadeJob, DialogBoxId::ItemUpgrade, DialogBoxId::GiveItem, DialogBoxId::Slates,
		DialogBoxId::ConfirmExchange, DialogBoxId::ChangeStatsMajestic, DialogBoxId::Resurrect,
		DialogBoxId::CommandHallMenu, DialogBoxId::RepairAll};

	/// <summary>Forgets what belonged to the player "me" was: closes its bound dialogs and drops its party list, whisper
	/// targets, effects, floating text, status flags (hold, confusion, poison, illusion), waiting weapon swaps and skill,
	/// item and pointing states. Runs while the send gate is still shut, so a
	/// dialog that answers the server as it closes sends nothing.</summary>
	static void forget_watched_state(CGame* game)
	{
		DialogBoxManager& dialogs = game->get_dialog_box_manager();
		for (const DialogBoxId::Type id : bound_dialogs)
		{
			if (dialogs.is_enabled(id)) dialogs.disable_dialog_box(id);
		}
		if (auto* party = dialogs.get_dialog_as<DialogBox_Party>(DialogBoxId::Party))
		{
			party->reset_members();
			party->clear_name_list();
			party->m_leader_name.clear();
			party->m_mode = DialogBox_Party::mode::main_menu;
		}
		ChatManager::get().clear_whispers();
		inventory_manager::get().drop_waiting_swaps();
		game->m_player->m_paralyze = false;
		game->m_player->m_is_confusion = false;
		game->m_player->m_is_poisoned = false;
		if (game->m_effect_manager) game->m_effect_manager->clear_all_effects();
		game->get_floating_text().clear_all();
		if (Screen_OnGame* on_game = game->on_game())
		{
			on_game->m_total_party_member = 0;
			on_game->m_party_status = 0;
			on_game->m_skill_using_status = false;
			on_game->m_item_using_status = false;
			on_game->m_is_get_pointing_mode = false;
			on_game->m_point_command_type = -1;
			on_game->m_ilusion_owner_h = 0;
		}
	}

	/// <summary>Whether a chat request is "/spectate", alone or followed by a blank (the server's own test).</summary>
	static bool is_spectate_command(const char* data, std::size_t size)
	{
		constexpr std::size_t header_size = sizeof(hb::net::PacketRequestHeaderOnly);
		if (size <= header_size) return false;
		std::string_view text(data + header_size, size - header_size);
		text = text.substr(0, text.find('\0'));
		constexpr std::string_view command = "/spectate";
		if (text.size() < command.size()) return false;
		const bool same = std::equal(command.begin(), command.end(), text.begin(), [](char a, char b)
		{
			return a == std::tolower(static_cast<unsigned char>(b));
		});
		return same && ((text.size() == command.size()) || (text[command.size()] == ' ') || (text[command.size()] == '\t'));
	}

	/// <summary>Set by a begin or an end, cleared by the snapshot that follows; kept apart from spectate_state, which an
	/// end resets.</summary>
	static bool& snapshot_pending()
	{
		static bool pending = false;
		return pending;
	}

	bool is_active()
	{
		return spectate_state::get().active;
	}

	bool awaits_snapshot()
	{
		return snapshot_pending();
	}

	void on_snapshot()
	{
		snapshot_pending() = false;
	}

	const watched_player& watched()
	{
		return spectate_state::get().player;
	}

	void reset()
	{
		spectate_state::get() = spectate_state{};
		snapshot_pending() = false;
	}

	void on_begin(CGame* game, const char* data, std::uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifySpectateBegin>(data, msg_size);
		if (!pkt) return;
		spectate_state& state = spectate_state::get();
		if (!state.active)
		{
			state.own_name = game->m_player->m_player_name;
			save_own_state(game, state);
			state.active = true;
		}
		state.player.name = hb::client::read_fixed_text(pkt->name);
		state.player.side = pkt->side;
		state.player.object_id = pkt->object_id;
		state.player.position = pkt->position;
		state.player.count = pkt->count;

		// Before the snapshot, which places "me" under this name
		game->m_player->m_player_name = state.player.name;
		snapshot_pending() = true;
		stop_controls(game);
		forget_watched_state(game);
		game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::OnlineList);
		keep_bar(game);
		event_list_manager::get().add_event(hb::client::tr("notice.spectate.watching", {{"name", state.player.name}}), 10);
	}

	void on_end(CGame* game, const char* data, std::uint32_t msg_size)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifySpectateEnd>(data, msg_size);
		if (!pkt) return;
		static constexpr std::array<std::string_view, 8> reason_keys = {
			"notice.spectate.end.left", "notice.spectate.end.no_players", "notice.spectate.end.gm_mode_off",
			"notice.spectate.end.teleported", "notice.spectate.end.not_found", "notice.spectate.end.usage",
			"notice.spectate.end.cannot_watch", "notice.spectate.end.invis_refused"};
		if (pkt->reason < reason_keys.size())
			event_list_manager::get().add_event(hb::client::tr(reason_keys[pkt->reason]), 10);

		spectate_state& state = spectate_state::get();
		if ((pkt->ends == 0) || !state.active) return;
		// Before the GM's own snapshot, which places "me" under this name; forgotten while the gate is still shut
		game->m_player->m_player_name = state.own_name;
		stop_controls(game);
		forget_watched_state(game);
		restore_own_state(game, state);
		reset();
		snapshot_pending() = true;
		keep_bar(game);
	}

	bool admits_packet(const char* data, std::size_t size)
	{
		if (!is_active()) return true;
		std::uint32_t msg_id = 0;
		if (size < sizeof(msg_id)) return false;
		std::memcpy(&msg_id, data, sizeof(msg_id));
		if ((msg_id == MsgId::CommandCheckConnection) || (msg_id == MsgId::RequestServerTime)) return true;
		return (msg_id == MsgId::CommandChatMsg) && is_spectate_command(data, size);
	}

	void follow_self(CGame* game, const hb::client::entity_event& ev)
	{
		if (!is_active() || ((ev.map_x == -1) && (ev.map_y == -1))) return;
		CPlayer& player = *game->m_player;
		if (hb::shared::object_id::ToRealID(ev.object_id) != static_cast<uint16_t>(player.m_player_object_id)) return;
		player.m_player_x = ev.map_x;
		player.m_player_y = ev.map_y;
		if ((ev.dir >= 1) && (ev.dir <= 8)) player.m_player_dir = ev.dir;
	}

	void keep_bar(CGame* game)
	{
		// The HUD panel stays up while watching (it hides its own combat controls); only the cycle dialog comes and goes
		DialogBoxManager& dialogs = game->get_dialog_box_manager();
		if (is_active())
		{
			if (!dialogs.is_enabled(DialogBoxId::HudPanel)) dialogs.enable_dialog_box(DialogBoxId::HudPanel, 0, 0, 0);
			if (!dialogs.is_enabled(DialogBoxId::SpectateBar)) dialogs.enable_dialog_box(DialogBoxId::SpectateBar, 0, 0, 0);
		}
		else if (dialogs.is_enabled(DialogBoxId::SpectateBar))
		{
			dialogs.disable_dialog_box(DialogBoxId::SpectateBar);
		}
	}

	void send_command(CGame* game, std::string_view sub)
	{
		std::string text = "/spectate ";
		text += sub;
		hb::client::send_chat_message(game, text);
	}
}
