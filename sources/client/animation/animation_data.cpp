// animation_data.cpp: loading animations.json into the clip library (HH-0140).

#include "animation_data.h"

#include "json.hpp"
#include "log.h"
#include "game/action/action_def.h"
#include "owner_type.h"

#include <algorithm>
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

	/// <summary>The action a clip key names (the shared table's name column), or -1 for an unknown key.</summary>
	/// <tags>animation clip, action table</tags>
	int action_id(std::string_view name)
	{
		const hb::shared::action::action_def* row = hb::shared::action::find_def_by_name(name);
		return row != nullptr ? row->id : -1;
	}

	/// <summary>Checks at compile time that every action with a clip key fits TotalAction, because parse_actions
	/// indexes a kind's clips by action_id().</summary>
	constexpr bool named_actions_fit()
	{
		for (const hb::shared::action::action_def& row : hb::shared::action::action_defs)
		{
			if (!row.name.empty() && (row.id < 0 || row.id >= TotalAction))
			{
				return false;
			}
		}
		return true;
	}
	static_assert(named_actions_fit());

	bool valid_action(int action)
	{
		return action >= 0 && action < TotalAction;
	}

	bool valid_owner_type(int owner_type)
	{
		return owner_type >= 0 && owner_type < TotalCharacters;
	}

	constexpr std::array<std::string_view, frame_event_kind::count> event_names = {
		"none", "sound_character", "sound_character_unpanned", "sound_monster", "sound_effect", "glare_stars",
		"angel_stars", "glare_trail", "footprint_trail", "dash_dust", "swing_blade", "swing_heavy", "swing_bow", "dash_swing", "critical_hit",
		"attack_release", "mage_hero_set", "mass_mm_aura", "hit", "hit_npc", "ice_golem_mist", "ice_golem_aura",
		"turret_bolt", "turret_arrow", "npc_arrow", "crusade_explosion",
	};
	// One name per kind, in enum order: a missing name would leave an empty entry at the end.
	static_assert(!event_names.back().empty(), "event_names lacks a name for a frame_event_kind");

	/// <summary>The built-in frame events (the old per-frame switches) of player or of NPC owner types.</summary>
	/// <tags>frame event, builtin clips</tags>
	void add_builtin_events(library::clip_table& table, bool players)
	{
		for (const legacy_frame_event& entry : legacy_frame_events())
		{
			if (hb::shared::owner::is_player(entry.owner_type) != players)
			{
				continue;
			}
			const frame_event_kind::type kind = frame_event_kind::from_name(entry.name);
			if (kind == frame_event_kind::none)
			{
				hb::logger::error("animations: built-in frame event '{}' has no handler", entry.name);
				continue;
			}
			table[entry.owner_type][entry.action].events.push_back({ entry.frame, kind, entry.value });
		}
	}

	/// <summary>The player clips of the shared action table (what PlayerAnim read), with their built-in frame
	/// events.</summary>
	/// <tags>builtin clips, player, action table</tags>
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
		add_builtin_events(table, true);
	}

	/// <summary>The clips without data, as before HH-0140: players from the shared action table, every other
	/// owner type from the old NPC table (unset cells 0 frames / 0 ms, Move 8 frames), each with the
	/// events of the old per-frame switches.</summary>
	/// <tags>builtin clips, npc table, frame event</tags>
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
		add_builtin_events(table, false);
		fill_player_clips(table);
	}

	// One action of a kind as read. An action the kind does not list stays empty; one it lists with values out of range
	// takes the built-in cell of each owner type the kind covers.
	struct kind_action
	{
		clip value;
		bool listed = false;
		bool valid = false;
	};
	using kind_actions = std::array<kind_action, TotalAction>;

	/// <summary>One kind's actions; throws json::exception on a wrong type.</summary>
	/// <tags>animations.json, clip parsing</tags>
	kind_actions parse_actions(const json& actions, const std::string& kind_name)
	{
		kind_actions clips{};
		for (const auto& [name, value] : actions.items())
		{
			const int action = action_id(name);
			if (action < 0)
			{
				hb::logger::warn("animations: kind {} has an unknown action '{}', ignored", kind_name, name);
				continue;
			}
			clips[action].listed = true;
			const int frames = value.at("frames").get<int>();
			const int frame_ms = value.at("frame_ms").get<int>();
			if (frames < 1 || frames > max_frames || frame_ms < 0 || frame_ms > max_frame_ms)
			{
				hb::logger::warn("animations: kind {} action {} has frames {} / frame_ms {} out of range; it keeps the "
					"built-in clip", kind_name, name, frames, frame_ms);
				continue;
			}
			clips[action].valid = true;
			clip& out = clips[action].value;
			out.max_frame = static_cast<int16_t>(frames - 1);
			out.frame_ms = static_cast<int16_t>(frame_ms);
			out.loop = value.value("loop", false);
			if (value.contains("events"))
			{
				for (const json& event : value.at("events"))
				{
					const std::string event_name = event.at("name").get<std::string>();
					const int frame = event.at("frame").get<int>();
					const frame_event_kind::type kind = frame_event_kind::from_name(event_name);
					if (kind == frame_event_kind::none)
					{
						hb::logger::warn("animations: kind {} action {} has an unknown frame event '{}', dropped",
							kind_name, name, event_name);
						continue;
					}
					// frames itself is the finish step, one past the last frame.
					if (frame < 0 || frame > frames)
					{
						hb::logger::warn("animations: kind {} action {} has a frame event on frame {}, outside 0..{}; "
							"dropped", kind_name, name, frame, frames);
						continue;
					}
					out.events.push_back({ static_cast<int16_t>(frame), kind, event.value("value", 0) });
				}
				// The dispatcher walks the events in frame order; JSON order is the author's.
				std::stable_sort(out.events.begin(), out.events.end(),
					[](const frame_event& a, const frame_event& b) { return a.frame < b.frame; });
			}
		}
		return clips;
	}

	/// <summary>One owner type's row from a kind: unlisted actions empty, out-of-range ones and a player clip
	/// that could never finish (more than one frame at 0 ms, which would hold the action lock) the
	/// built-in cell.</summary>
	/// <tags>animations.json, owner type, action lock</tags>
	void apply_kind(const kind_actions& clips, int owner_type, const library::clip_table& builtin,
		library::clip_table& table, const std::string& kind_name, std::array<bool, TotalAction>& warned)
	{
		const bool player = hb::shared::owner::is_player(static_cast<short>(owner_type));
		for (int action = 0; action < TotalAction; action++)
		{
			const kind_action& entry = clips[action];
			clip& out = table[owner_type][action];
			if (!entry.listed)
			{
				out = clip{};
				continue;
			}
			if (entry.valid && player && entry.value.max_frame > 0 && entry.value.frame_ms == 0)
			{
				if (!warned[action])
				{
					warned[action] = true;
					hb::logger::warn("animations: kind {} gives a player action {} {} frames at 0 ms, which never "
						"finishes; it keeps the built-in clip", kind_name, action, entry.value.max_frame + 1);
				}
				out = builtin[owner_type][action];
				continue;
			}
			out = entry.valid ? entry.value : builtin[owner_type][action];
		}
	}

#ifdef _DEBUG
	/// <summary>Every cell of the loaded data against the built-in clips (the tables it replaced). A
	/// difference is a tuning, or a migration error.</summary>
	/// <tags>animations.json, legacy table, debug compare</tags>
	void compare_with_legacy(const library::clip_table& table, const library::clip_table& builtin)
	{
		int cells = 0;
		int differ = 0;
		int events_differ = 0;
		for (int owner_type = 0; owner_type < TotalCharacters; owner_type++)
		{
			for (int action = 0; action < TotalAction; action++)
			{
				const clip& got = table[owner_type][action];
				const clip& want = builtin[owner_type][action];
				cells++;
				if (got.max_frame != want.max_frame || got.frame_ms != want.frame_ms || got.loop != want.loop)
				{
					differ++;
					hb::logger::warn("animations: owner type {} action {} is max_frame {} / {} ms / loop {}, the 3.82 table "
						"has {} / {} ms / loop {}", owner_type, action, got.max_frame, got.frame_ms, got.loop,
						want.max_frame, want.frame_ms, want.loop);
				}
				if (got.events != want.events)
				{
					events_differ++;
					hb::logger::warn("animations: owner type {} action {} has {} frame events, the 3.82 switches {} (or "
						"different frames, names or values)", owner_type, action, got.events.size(), want.events.size());
				}
			}
		}
		hb::logger::log("animations: {} of {} cells equal the 3.82 tables", cells - differ, cells);
		hb::logger::log("animations: {} of {} cells carry the 3.82 frame events", cells - events_differ, cells);
	}
#endif
} // namespace

frame_event_kind::type frame_event_kind::from_name(std::string_view name)
{
	for (size_t i = 1; i < event_names.size(); i++)
	{
		if (event_names[i] == name)
		{
			return static_cast<type>(i);
		}
	}
	return none;
}

library& library::get()
{
	static library instance;
	return instance;
}

library::library()
{
	fill_builtin_clips(m_clips);
}

int library::resolve(int owner_type, int action) const
{
	if (!valid_owner_type(owner_type))
	{
		return -1;
	}
	if (valid_action(action))
	{
		const clip& found = m_clips[owner_type][action];
		if (found.max_frame != 0 || found.frame_ms != 0)
		{
			return action;
		}
	}
	// A player action with no clip plays stop (PlayerAnim::from_action's default).
	if (hb::shared::owner::is_player(static_cast<short>(owner_type)))
	{
		return Type::stop;
	}
	return valid_action(action) ? action : -1;
}

const clip& library::find(int owner_type, int action) const
{
	static const clip none{};
	const int playing = resolve(owner_type, action);
	return playing < 0 ? none : m_clips[owner_type][playing];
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
	auto builtin = std::make_unique<clip_table>();
	fill_builtin_clips(*builtin);
	try
	{
		const json root = json::parse(file);
		const json& kinds = root.at("kinds");

		// The default kind first, for every NPC owner type; then the built-in player clips, so data without a player
		// kind keeps them; then each kind replaces the owner types it lists.
		for (const json& kind : kinds)
		{
			if (kind.at("name").get<std::string>() == "default")
			{
				const kind_actions clips = parse_actions(kind.at("actions"), "default");
				std::array<bool, TotalAction> warned{};
				for (int owner_type = 0; owner_type < TotalCharacters; owner_type++)
				{
					if (hb::shared::owner::is_player(static_cast<short>(owner_type)))
					{
						continue;
					}
					apply_kind(clips, owner_type, *builtin, *next, "default", warned);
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
			const kind_actions clips = parse_actions(kind.at("actions"), name);
			std::array<bool, TotalAction> warned{};
			for (const json& owner : kind.at("owner_types"))
			{
				const int owner_type = owner.get<int>();
				if (!valid_owner_type(owner_type))
				{
					hb::logger::warn("animations: kind {} lists owner type {} out of range, skipped", name, owner_type);
					continue;
				}
				apply_kind(clips, owner_type, *builtin, *next, name, warned);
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
	compare_with_legacy(m_clips, *builtin);
#endif
	return true;
}

} // namespace hb::client::animation
