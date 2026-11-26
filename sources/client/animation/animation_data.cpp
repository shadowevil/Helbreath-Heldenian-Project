// animation_data.cpp: loading animations.json into the clip library (HH-0140).

#include "animation_data.h"

#include "json.hpp"
#include "log.h"
#include "game/action/action_def.h"
#include "owner_type.h"

#include <fstream>
#include <memory>
#include <string_view>

namespace hb::client::animation
{

namespace
{
	using json = nlohmann::json;
	namespace Type = hb::shared::action::Type;
	using hb::client::config::TotalAction;
	using hb::client::config::TotalCharacters;

	constexpr int max_frames = 127;     // the frame index is an int8_t
	constexpr int max_frame_ms = 10000;

	struct action_name
	{
		std::string_view name;
		int id;
	};

	constexpr std::array<action_name, 10> action_names = {{
		{ "stop", Type::stop },
		{ "move", Type::Move },
		{ "run", Type::Run },
		{ "attack", Type::Attack },
		{ "magic", Type::Magic },
		{ "get_item", Type::GetItem },
		{ "damage", Type::Damage },
		{ "damage_move", Type::DamageMove },
		{ "attack_move", Type::AttackMove },
		{ "dying", Type::Dying },
	}};

	int action_id(std::string_view name)
	{
		for (const action_name& entry : action_names)
		{
			if (entry.name == name)
			{
				return entry.id;
			}
		}
		return -1;
	}

	bool valid_action(int action)
	{
		return action >= 0 && action < TotalAction;
	}

	bool valid_owner_type(int owner_type)
	{
		return owner_type >= 0 && owner_type < TotalCharacters;
	}

	// The player clips of the shared action table (what PlayerAnim read).
	void fill_player_clips(library::clip_table& table)
	{
		for (const hb::shared::action::action_def& row : hb::shared::action::action_defs)
		{
			if (!valid_action(row.id))
			{
				continue;
			}
			for (int owner_type = hb::shared::owner::PlayerFirst; owner_type <= hb::shared::owner::PlayerLast; owner_type++)
			{
				table[owner_type][row.id] = clip{ row.max_frame, row.frame_time_ms, row.loops, {} };
			}
		}
	}

	// The clips without data, as before HH-0140: players from the shared action table, every other owner type from the
	// old NPC table (unset cells 0 frames / 0 ms, Move 8 frames).
	void fill_builtin_clips(library::clip_table& table)
	{
		auto legacy = std::make_unique<legacy_frame_table>();
		fill_legacy_frame_table(*legacy);
		for (int owner_type = 0; owner_type < TotalCharacters; owner_type++)
		{
			for (int action = 0; action < TotalAction; action++)
			{
				const legacy_frame_cell& cell = (*legacy)[owner_type][action];
				table[owner_type][action] = clip{ cell.max_frame, cell.frame_time, false, {} };
			}
		}
		fill_player_clips(table);
	}

	using kind_clips = std::array<clip, TotalAction>;

	// One kind's actions; throws json::exception on a wrong type.
	kind_clips parse_actions(const json& actions, const std::string& kind_name)
	{
		kind_clips clips{};
		for (const auto& [name, value] : actions.items())
		{
			const int action = action_id(name);
			if (action < 0)
			{
				hb::logger::warn("animations: kind {} has an unknown action '{}', ignored", kind_name, name);
				continue;
			}
			const int frames = value.at("frames").get<int>();
			const int frame_ms = value.at("frame_ms").get<int>();
			if (frames < 1 || frames > max_frames || frame_ms < 0 || frame_ms > max_frame_ms)
			{
				hb::logger::warn("animations: kind {} action {} has frames {} / frame_ms {} out of range; that action will "
					"not play (a player plays stop instead)", kind_name, name, frames, frame_ms);
				continue;
			}
			clip& out = clips[action];
			out.max_frame = static_cast<int16_t>(frames - 1);
			out.frame_ms = static_cast<int16_t>(frame_ms);
			out.loop = value.value("loop", false);
			if (value.contains("events"))
			{
				for (const json& event : value.at("events"))
				{
					out.events.push_back({ event.at("frame").get<int16_t>(), event.at("name").get<std::string>(),
						event.value("value", 0) });
				}
			}
		}
		return clips;
	}

#ifdef _DEBUG
	// Every cell of the loaded data against the built-in clips (the tables it replaced). A difference is a tuning, or
	// a migration error.
	void compare_with_legacy(const library::clip_table& table)
	{
		auto builtin = std::make_unique<library::clip_table>();
		fill_builtin_clips(*builtin);
		int cells = 0;
		int differ = 0;
		for (int owner_type = 0; owner_type < TotalCharacters; owner_type++)
		{
			for (int action = 0; action < TotalAction; action++)
			{
				const clip& got = table[owner_type][action];
				const clip& want = (*builtin)[owner_type][action];
				cells++;
				if (got.max_frame != want.max_frame || got.frame_ms != want.frame_ms || got.loop != want.loop)
				{
					differ++;
					hb::logger::warn("animations: owner type {} action {} is max_frame {} / {} ms / loop {}, the 3.82 table "
						"has {} / {} ms / loop {}", owner_type, action, got.max_frame, got.frame_ms, got.loop,
						want.max_frame, want.frame_ms, want.loop);
				}
			}
		}
		hb::logger::log("animations: {} of {} cells equal the 3.82 tables", cells - differ, cells);
	}
#endif
} // namespace

library& library::get()
{
	static library instance;
	return instance;
}

library::library()
{
	fill_builtin_clips(m_clips);
}

const clip& library::find(int owner_type, int action) const
{
	static const clip none{};
	if (!valid_owner_type(owner_type))
	{
		return none;
	}
	if (valid_action(action))
	{
		const clip& found = m_clips[owner_type][action];
		if (found.max_frame != 0 || found.frame_ms != 0)
		{
			return found;
		}
	}
	// A player action with no clip plays stop (PlayerAnim::from_action's default).
	if (hb::shared::owner::is_player(static_cast<short>(owner_type)))
	{
		return m_clips[owner_type][Type::stop];
	}
	return valid_action(action) ? m_clips[owner_type][action] : none;
}

bool library::load(const std::string& path)
{
	std::ifstream file(path);
	if (!file.is_open())
	{
		hb::logger::error("animations: cannot open {}; entities keep the clips they had (built-in 3.82 tables before the "
			"first load)", path);
		return false;
	}

	auto next = std::make_unique<clip_table>();
	try
	{
		const json root = json::parse(file);
		const json& kinds = root.at("kinds");

		// The default kind first, for every owner type; then the built-in player clips, so data without a player kind
		// keeps them; then each kind replaces the owner types it lists.
		for (const json& kind : kinds)
		{
			if (kind.at("name").get<std::string>() == "default")
			{
				const kind_clips clips = parse_actions(kind.at("actions"), "default");
				for (kind_clips& owner_clips : *next)
				{
					owner_clips = clips;
				}
			}
		}
		fill_player_clips(*next);
		for (const json& kind : kinds)
		{
			const std::string name = kind.at("name").get<std::string>();
			if (name == "default")
			{
				continue;
			}
			const kind_clips clips = parse_actions(kind.at("actions"), name);
			for (const json& owner : kind.at("owner_types"))
			{
				const int owner_type = owner.get<int>();
				if (!valid_owner_type(owner_type))
				{
					hb::logger::warn("animations: kind {} lists owner type {} out of range, skipped", name, owner_type);
					continue;
				}
				(*next)[owner_type] = clips;
			}
		}
	}
	catch (const json::exception& e)
	{
		hb::logger::error("animations: {} is malformed ({}); entities keep the clips they had (built-in 3.82 tables "
			"before the first load)", path, e.what());
		return false;
	}

	m_clips = std::move(*next);
#ifdef _DEBUG
	compare_with_legacy(m_clips);
#endif
	return true;
}

} // namespace hb::client::animation
