#pragma once

#include "action_id.h"  // Include shared definitions
#include "game/action/action_def.h"

// Client-specific definitions for animation and rendering
namespace hb::client::config
{
// One past the highest action id that has a clip key in the shared table (HH-0265 C7). The clip arrays are indexed by
// action id, so this is their size; NullAction (no clip key) never indexes them.
constexpr int named_action_count()
{
	int highest = -1;
	for (const hb::shared::action::action_def& row : hb::shared::action::action_defs)
	{
		if (!row.name.empty() && row.id > highest)
		{
			highest = row.id;
		}
	}
	return highest + 1;
}

constexpr int TotalCharacters = 120;
constexpr int TotalAction = named_action_count();
static_assert(TotalAction == 11);
constexpr int ObjectDead = 101;
} // namespace hb::client::config
