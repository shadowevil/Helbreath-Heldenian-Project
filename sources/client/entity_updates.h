// entity_updates.h: The EntityUpdates frames: their decoding, the entity event each entry becomes, and what it does

#pragma once

#include <cstdint>
#include <string>

#include "appearance.h"
#include "claude_testing.h"
#include "direction_helpers.h"
#include "player_status_data.h"

class CGame;
using hb::shared::direction::direction;

namespace hb::client
{
	// One entity update, from one EntityUpdates entry (HH-0207). entity_updates_handler only fills it; apply_entity_event
	// holds every side effect.
	struct entity_event
	{
		enum class kind
		{
			motion,      // event_type is a Type::* value (stop, move, attack, damage, ...)
			appear,      // entity enters view
			leave,       // entity leaves view
		};

		kind what = kind::motion;
		uint16_t event_type = 0;
		uint16_t object_id = 0;
		short map_x = -1;
		short map_y = -1;
		short owner_type = 0;
		short npc_config_id = -1;
		int value1 = 0;
		short value2 = 0;
		short value3 = 0;
		uint8_t damage_flags = 0; // hb::shared::action::damage_flag of a damage, damage_move or dying event
		int location = 0;
		direction dir = direction{};
		std::string name;
		hb::shared::entity::PlayerAppearance appearance;
		hb::shared::entity::PlayerStatus status;
	};

	/// <summary>Decodes an EntityUpdates frame and applies each entry as an entity event: a body places or creates the whole entity, a bodiless entry updates one the client holds.</summary>
	/// <tags>entity updates, protocol, decode, map owner, test hooks</tags>
	/// <remarks>A refused frame is dropped whole. The test hooks (Debug) can hold a frame back or apply an entry as if its entity were unheld (HH-0247, HH-0248).</remarks>
	void entity_updates_handler(CGame* game, const char* data, uint32_t msg_size);

	// apply_entity_event's reactions by action, after set_owner (the client action rows' on_event, HH-0265 C5)

	/// <summary>Reacts to a cast: shows the spell's name over the caster.</summary>
	/// <tags>entity event, magic, floating text</tags>
	void react_to_cast(CGame* game, const entity_event& ev);

	/// <summary>Reacts to a death: shows the killing blow's damage text.</summary>
	/// <tags>entity event, dying, damage, floating text</tags>
	void react_to_dying(CGame* game, const entity_event& ev);

	/// <summary>Reacts to a hit: for the local player, locks the controller for the hit reaction and cancels targeting; shows the damage number over the victim.</summary>
	/// <tags>combat, hit, damage, floating text, action lock</tags>
	void react_to_hit(CGame* game, const entity_event& ev);

	/// <summary>Reacts to a swing: logs the magic name in value3 of the local player's own swing.</summary>
	/// <tags>entity event, attack, event list</tags>
	void react_to_swing(CGame* game, const entity_event& ev);

#ifdef DEF_CLAUDE_TESTING
	/// <summary>Releases the held EntityUpdates frames that are due, replaying each through the handler.</summary>
	/// <tags>test hooks, entity updates, replay</tags>
	void entity_test_pump(CGame* game);

	/// <summary>Handles every held EntityUpdates frame now.</summary>
	/// <tags>test hooks, entity updates, replay</tags>
	void entity_test_release_all(CGame* game);
#endif
}
