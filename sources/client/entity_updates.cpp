#include "entity_updates.h"
#include "fixed_text.h"
#include "action/action_handlers.h"
#include "action/reconcile.h"
#include "agent_journal.h"
#include "client_log_channels.h"
#include "client_magic.h"
#include "client_npc_config.h"
#include "client_skills.h"
#include "effect_manager.h"
#include "event_list_manager.h"
#include "floating_text_manager.h"
#include "game.h"
#include "game/action/action_def.h"
#include "game_timer.h"
#include "localization.h"
#include "log.h"
#include "map_data.h"
#include "object_id_range.h"
#include "owner_type.h"
#include "packet/packet_entity.h"
#include "packet/shared_packets.h"
#include "screen_on_game.h"
#include "server_text.h"
#include "spectate_view.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <utility>
#include <vector>

using namespace hb::shared::net;
using namespace hb::shared::action;
using namespace hb::shared::direction;

namespace hb::client
{
	/// <summary>Returns the Type:: action an entry op stands for on the client (set_owner, the animation tables): the row whose wire_op it is.</summary>
	/// <remarks>appear, leave, count and any unknown op have no row and stand for stop.</remarks>
	static short action_of(hb::net::entity_op::type op)
	{
		const hb::shared::action::action_def* row = hb::shared::action::find_def_by_wire_op(op);
		return row != nullptr ? static_cast<short>(row->id) : static_cast<short>(Type::stop);
	}

	/// <summary>Records a refused EntityUpdates frame: journaled every time (Debug), logged once per reason per process.</summary>
	static void on_entity_updates_refused(hb::net::entity_updates_refusal why, uint32_t msg_size)
	{
#ifdef DEF_CLAUDE_TESTING
		hb::client::journal_record(hb::client::journal_channel::net_warnings, "entity_updates_refused", [&](hb::client::journal_fields& fields)
		{
			fields.add("reason", hb::net::entity_updates_refusal_name(why)).add("bytes", msg_size);
		});
#endif
		static std::array<bool, static_cast<std::size_t>(hb::net::entity_updates_refusal::count)> s_logged{};
		bool& logged = s_logged[static_cast<std::size_t>(why)];
		if (logged) return;
		logged = true;
		hb::logger::warn<hb::log_channel::network>("EntityUpdates frame refused ({}, {} bytes); further refusals for this reason are not logged",
			hb::net::entity_updates_refusal_name(why), msg_size);
	}

	/// <summary>Applies one entity event to the map: appear and leave place or remove the owner, a motion updates it, and the action's own reaction then runs.</summary>
	/// <tags>entity, map owner, npc, motion, combat mode, halo</tags>
	/// <remarks>The local player's own NullAction also refreshes its appearance and status and toggles combat mode, and does not touch the map while the player is stepping.</remarks>
	static void apply_entity_event(CGame* game, entity_event& ev)
	{
		const auto object_id = ev.object_id;
		const auto event_type = ev.event_type;
		auto& name = ev.name;
		const auto& appearance = ev.appearance;
		const auto& status = ev.status;
		const auto owner_type = ev.owner_type;
		const auto move_dir = ev.dir;
		const auto npc_config_id = ev.npc_config_id;
		const auto value1 = ev.value1;
		const auto value2 = ev.value2;
		const auto value3 = ev.value3;

		switch (ev.what) {
		case entity_event::kind::appear:
			game->m_map_data->set_owner(object_id, ev.map_x, ev.map_y, owner_type, move_dir, appearance, status, name, Type::stop, 0, 0, 0, 0, 0, npc_config_id);
			switch (owner_type) {
			case hb::shared::owner::LightWarBeetle: // LWB
			case hb::shared::owner::GodsHandKnight: // GHK
			case hb::shared::owner::GodsHandKnightCK: // GHKABS
			case hb::shared::owner::TempleKnight: // TK
			case hb::shared::owner::BattleGolem: // BG
				game->m_effect_manager->add_effect(EffectType::WHITE_HALO, (ev.map_x) * 32, (ev.map_y) * 32, 0, 0, 0);
				break;
			}
			game->get_floating_text().remove_by_object_id(object_id);
			return;

		case entity_event::kind::leave:
			game->m_map_data->set_owner(object_id, -1, -1, owner_type, move_dir, appearance, status, name, Type::stop, 0, 0, 0, 0, 0, npc_config_id);
			game->get_floating_text().remove_by_object_id(object_id);
			return;

		case entity_event::kind::motion:
			break;
		}

		const auto map_x = ev.map_x;
		const auto map_y = ev.map_y;
		const auto location = ev.location;

		if (hb::shared::object_id::IsNpcID(object_id)) {
			game->m_last_npc_event_time = GameClock::get_time_ms();
		}
		// A spectating GM's "me" moves only by the stream
		hb::client::spectate::follow_self(game, ev);

		if ((event_type == Type::NullAction) && (name == game->m_player->m_player_name))
		{
			game->m_player->m_player_type = owner_type;
			const bool prev_combat_mode = game->m_player->m_playerAppearance.is_walking;
			game->m_player->m_playerAppearance = appearance;
			game->m_player->m_playerStatus = status;
			game->m_player->m_is_gm_mode = game->m_player->m_playerStatus.gm_mode;
			// Across a spectate start, switch or leave the previous appearance was another player's: no notice then
			const bool notify = !hb::client::spectate::awaits_snapshot();
			if (!prev_combat_mode)
			{
				if (appearance.is_walking)
				{
					if (notify) event_list_manager::get().add_event(hb::client::tr("notice.combat_mode.attack"), 10);
					game->m_player->m_is_combat_mode = true;
				}
			}
			else
			{
				if (!appearance.is_walking)
				{
					if (notify) event_list_manager::get().add_event(hb::client::tr("notice.combat_mode.peace"), 10);
					game->m_player->m_is_combat_mode = false;
				}
			}
			if (!is_step(game->m_player->m_Controller.get_command())) { game->m_map_data->set_owner(object_id, map_x, map_y, owner_type, move_dir, appearance, status, name, (char)event_type, value1, value2, value3, location, 0, npc_config_id); }
#ifdef DEF_CLAUDE_TESTING
			else
			{
				hb::client::journal_record(hb::client::journal_channel::net_packet, "entity_event_skipped", [&](hb::client::journal_fields& fields)
				{
					fields.add("object_id", object_id).add("reason", "local_player_moving");
				});
			}
#endif
		}
		else { game->m_map_data->set_owner(object_id, map_x, map_y, owner_type, move_dir, appearance, status, name, (char)event_type, value1, value2, value3, location, 0, npc_config_id); }

		if (const hb::client::action::action_handler* handler = hb::client::action::find_handler(event_type);
			handler != nullptr && handler->on_event != nullptr)
		{
			handler->on_event(game, ev);
		}
	}

	void react_to_cast(CGame* game, const entity_event& ev)
	{
		game->get_floating_text().remove_by_object_id(hb::shared::object_id::ToRealID(ev.object_id));
		if (const CMagic* magic = hb::client::magic_config(game, ev.value1))
		{
			const std::string text = tr("floating.magic.cast_name", {{"spell", server_text::text(magic->m_name_key)}});
			game->get_floating_text().add_notify_text(notify_text_type::magic_cast_name, text, game->m_cur_time,
				hb::shared::object_id::ToRealID(ev.object_id), game->m_map_data.get());
		}
	}

	void react_to_dying(CGame* game, const entity_event& ev)
	{
		game->get_floating_text().remove_by_object_id(hb::shared::object_id::ToRealID(ev.object_id));
		game->get_floating_text().add_damage_from_value(ev.value1, ev.damage_flags, true, game->m_cur_time,
			hb::shared::object_id::ToRealID(ev.object_id), game->m_map_data.get());
	}

	void react_to_hit(CGame* game, const entity_event& ev)
	{
		if (ev.name == game->m_player->m_player_name)
		{
			// Walking, set_owner did not start the hit reaction: the step plays on
			const bool while_walking = is_step(game->m_player->m_Controller.get_command());
			// Even a hit that deals no damage cancels the countdown (d-119).
			if (game->on_game()->cancel_logout())
				event_list_manager::get().add_event(tr("notice.logout.countdown_stopped"), 10);
			game->on_game()->m_is_get_pointing_mode = false;
			game->on_game()->m_point_command_type = -1;
			hb::client::clear_skill_using_status(game);
			// Lock the controller until the hit reaction has played (its duration in the shared table); this also
			// cancels a cast in its animation phase. Without it, quick actions allows immediate movement after being hit.
			game->m_player->m_Controller.set_command(Type::stop);
			game->m_player->m_Controller.action().on_damaged(ev.event_type, GameClock::get_time_ms(), hb::client::action::action_timing(*game->m_player),
				while_walking);
		}
		game->get_floating_text().remove_by_object_id(hb::shared::object_id::ToRealID(ev.object_id));
		game->get_floating_text().add_damage_from_value(ev.value1, ev.damage_flags, false, game->m_cur_time,
			hb::shared::object_id::ToRealID(ev.object_id), game->m_map_data.get());
	}

	void react_to_swing(CGame* game, const entity_event& ev)
	{
		if (ev.object_id == game->m_player->m_player_object_id + hb::shared::object_id::NearbyOffset)
		{
			if (const CMagic* magic = hb::client::magic_config(game, ev.value3))
			{
				event_list_manager::get().add_event(server_text::text(magic->m_name_key), 10);
			}
		}
	}

	void entity_updates_handler(CGame* game, const char* data, uint32_t msg_size)
	{
		namespace entity_op = hb::net::entity_op;

		std::vector<hb::net::entity_entry> entries;
		const auto why = hb::net::decode_entity_updates(data, msg_size, entries);
		if (why != hb::net::entity_updates_refusal::none)
		{
			on_entity_updates_refused(why, msg_size);
			return;
		}

#ifdef DEF_CLAUDE_TESTING
		hb::client::journal_record(hb::client::journal_channel::net_packet, "entity_updates", [&](hb::client::journal_fields& fields)
		{
			// Each entry as id:op:body (body 1 = it carries a whole entity), the first 32 of them (HH-0247)
			constexpr std::size_t max_listed = 32;
			std::string list;
			for (std::size_t i = 0; i < entries.size() && i < max_listed; i++)
			{
				if (i != 0) list += ',';
				list += std::format("{}:{}:{}", entries[i].object_id, static_cast<int>(entries[i].op), entries[i].has_body ? 1 : 0);
			}
			fields.add("entries", entries.size()).add("bytes", msg_size).add("replayed", game->m_entity_test.replaying)
				.add("list", list).add("list_truncated", entries.size() > max_listed);
		});
		if (game->m_entity_test.hold_armed && !game->m_entity_test.replaying)
		{
			const auto wanted = [&](const hb::net::entity_entry& e)
			{
				return e.has_body && (game->m_entity_test.hold_id == 0 || e.object_id == game->m_entity_test.hold_id);
			};
			const auto match = std::find_if(entries.begin(), entries.end(), wanted);
			if (match != entries.end())
			{
				// The whole frame waits (its other entries too), then is handled as if it had just arrived
				game->m_entity_test.hold_armed = false;
				const auto due = game->m_entity_test.hold_until_release ? std::chrono::steady_clock::time_point::max()
					: std::chrono::steady_clock::now() + std::chrono::milliseconds(game->m_entity_test.hold_ms);
				game->m_entity_test.held.push_back({ std::vector<char>(data, data + msg_size), due });
				hb::client::journal_record(hb::client::journal_channel::net_packet, "entity_test_held", [&](hb::client::journal_fields& fields)
				{
					fields.add("object_id", match->object_id).add("entries", entries.size()).add("until_release", game->m_entity_test.hold_until_release)
						.add("ms", game->m_entity_test.hold_ms);
				});
				return;
			}
		}
#endif

		for (const auto& entry : entries)
		{
#ifdef DEF_CLAUDE_TESTING
			if (game->m_entity_test.forget_armed && entry.has_body && (entry.object_id == game->m_entity_test.forget_id))
			{
				// Applied as a body-less stop on the same tile: the client must drop it as unheld (entity_update_unheld) and
				// ask for nothing. With no request path, the id stays unheld until it leaves and enters again (HH-0248)
				game->m_entity_test.forget_armed = false;
				hb::client::journal_record(hb::client::journal_channel::net_packet, "entity_test_forced_unknown", [&](hb::client::journal_fields& fields)
				{
					fields.add("object_id", entry.object_id).add("op", static_cast<int>(entry.op));
				});
				entity_event unknown;
				unknown.what = entity_event::kind::motion;
				unknown.event_type = static_cast<uint16_t>(action_of(entity_op::stop));
				unknown.dir = static_cast<direction>(entry.dir);
				unknown.map_x = entry.pos.x;
				unknown.map_y = entry.pos.y;
				unknown.object_id = static_cast<uint16_t>(entry.object_id + hb::shared::object_id::NearbyOffset);
				apply_entity_event(game, unknown);
				continue;
			}
#endif
			entity_event ev;
			ev.what = (entry.op == entity_op::appear) ? entity_event::kind::appear
				: (entry.op == entity_op::leave) ? entity_event::kind::leave : entity_event::kind::motion;
			ev.event_type = static_cast<uint16_t>(action_of(entry.op));
			ev.dir = static_cast<direction>(entry.dir);

			const uint8_t parts = hb::net::entity_parts_of(entry.op);
			if (parts & hb::net::entity_part::pos)
			{
				ev.map_x = entry.pos.x;
				ev.map_y = entry.pos.y;
			}
			if (parts & hb::net::entity_part::attack)
			{
				ev.value1 = entry.attack.target_dx;
				ev.value2 = entry.attack.target_dy;
				ev.value3 = entry.attack.attack_type;
			}
			if (parts & hb::net::entity_part::magic)
			{
				ev.value1 = entry.magic.magic_type;
			}
			if (parts & hb::net::entity_part::damage)
			{
				ev.value1 = entry.damage.damage;
				ev.value2 = entry.damage.attacker_weapon;
				ev.damage_flags = entry.damage.flags;
			}

			if (entry.has_body)
			{
				// The whole entity: the real id places (or creates) it on its tile
				ev.object_id = entry.object_id;
				if (entry.kind == hb::shared::entity_kind::player)
				{
					const auto& body = entry.player_body;
					ev.owner_type = body.type;
					ev.name = hb::client::read_fixed_text(body.name);
					ev.appearance = body.appearance;
					ev.status = body.status;
					ev.location = body.dead;
				}
				else
				{
					const auto& body = entry.creature_body;
					ev.npc_config_id = body.config_id;
					ev.owner_type = hb::client::resolve_npc_type(game, ev.npc_config_id);
					ev.name = hb::client::read_fixed_text(body.name);
					ev.appearance.SetFromNpcAppearance(body.appearance);
					ev.status.SetFromEntityStatus(body.status);
					ev.location = body.dead;
				}
			}
			else if (entry.op == entity_op::leave)
			{
				ev.object_id = entry.object_id; // the removal path takes the real id
			}
			else
			{
				// An update for an entity the client holds: set_owner finds it by the offset id, and drops the update when
				// it cannot (entity_update_unheld, a broken invariant; HH-0248)
				ev.object_id = static_cast<uint16_t>(entry.object_id + hb::shared::object_id::NearbyOffset);
			}
#ifdef DEF_CLAUDE_TESTING
			// An entry with a body, or for an id the client does not hold: what the apply left (HH-0247)
			const bool held_before = game->m_map_data->holds_owner(static_cast<uint16_t>(entry.object_id));
			apply_entity_event(game, ev);
			if (entry.has_body || !held_before)
			{
				const bool held_after = game->m_map_data->holds_owner(static_cast<uint16_t>(entry.object_id));
				hb::client::journal_record(hb::client::journal_channel::net_packet, "entity_entry_applied", [&](hb::client::journal_fields& fields)
				{
					fields.add("object_id", entry.object_id).add("op", static_cast<int>(entry.op)).add("has_body", entry.has_body)
						.add("x", ev.map_x).add("y", ev.map_y).add("held_before", held_before).add("held_after", held_after);
				});
			}
#else
			apply_entity_event(game, ev);
#endif
		}
	}

#ifdef DEF_CLAUDE_TESTING
	void entity_test_pump(CGame* game)
	{
		if (game->on_game() == nullptr)
		{
			// Logout, disconnect or a screen change: nothing held or armed outlives the world it was meant for
			game->m_entity_test = CGame::entity_test_hooks{};
			return;
		}
		if (game->m_entity_test.held.empty()) return;
		const auto now = std::chrono::steady_clock::now();
		for (std::size_t i = 0; i < game->m_entity_test.held.size();)
		{
			if (game->m_entity_test.held[i].due > now)
			{
				i++;
				continue;
			}
			const std::vector<char> bytes = std::move(game->m_entity_test.held[i].bytes);
			game->m_entity_test.held.erase(game->m_entity_test.held.begin() + static_cast<std::ptrdiff_t>(i));
			hb::client::journal_record(hb::client::journal_channel::net_packet, "entity_test_released", [&](hb::client::journal_fields& fields)
			{
				fields.add("bytes", bytes.size());
			});
			game->m_entity_test.replaying = true;
			entity_updates_handler(game, bytes.data(), static_cast<uint32_t>(bytes.size()));
			game->m_entity_test.replaying = false;
		}
	}

	void entity_test_release_all(CGame* game)
	{
		for (auto& frame : game->m_entity_test.held)
		{
			frame.due = std::chrono::steady_clock::time_point::min();
		}
		entity_test_pump(game);
	}
#endif
}
