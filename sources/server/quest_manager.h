#pragma once

#include "common_types.h"
#include "quest.h"
#include "game.h"

class QuestManager
{
public:
	QuestManager();
	~QuestManager();

	void set_game(CGame* game) { m_game = game; }

	void init_arrays();
	void cleanup_arrays();

	/// <summary>TalkToNpc: the NPC the client names by its object id answers with its quest or its talk line.</summary>
	/// <tags>npc, talk, quest</tags>
	void npc_talk_handler(int client_h, uint16_t npc_object_id);
	void quest_accepted_handler(int client_h);
	void cancel_quest_handler(int client_h);
	void send_quest_contents(int client_h);
	void check_quest_environment(int client_h);
	bool check_is_quest_completed(int client_h);
	void clear_quest_status(int client_h);

	CQuest* m_quest_config_list[hb::server::config::MaxQuestType]{};

private:
	/// <summary>QuestReward (PacketNotifyQuestPrize): what the quest paid and the contribution it added, which the client shows as the prize and contribution lines.</summary>
	/// <tags>quest, reward, contribution, notify</tags>
	/// <remarks>reward_kind is a quest_reward_kind; item_id is set only for an item.</remarks>
	void send_quest_prize(int client_h, bool is_given, uint8_t reward_kind, int item_id, int amount, int contribution_change);

	CGame* m_game = nullptr;

	/// <summary>True when the giver may offer the quest to the player now: giver type, side, level range, contribution, skill, crusade state and contribution limit. The search for an offer and the accept both ask it.</summary>
	/// <tags>quest, offer</tags>
	bool is_offerable(int client_h, int quest_index, int who) const;

	/// <summary>Why the player cannot be offered a quest now: -2 when the player's town is not the town of this map, -3 for a player with kills (the talk's own answers), 0 when neither stops it.</summary>
	/// <tags>quest, offer</tags>
	int offer_block(int client_h) const;

	int talk_to_npc_result_cityhall(int client_h, int* quest_type, int* mode, int* reward_type, int* reward_amount, int* contribution, char* target_name, int* target_type, int* target_count, int* pX, int* pY, int* range);
	int talk_to_npc_result_guard(int client_h, int* quest_type, int* mode, int* reward_type, int* reward_amount, int* contribution, char* target_name, int* target_type, int* target_count, int* pX, int* pY, int* range);
	int search_for_quest(int client_h, int who, int* quest_type, int* mode, int* reward_type, int* reward_amount, int* contribution, char* target_name, int* target_type, int* target_count, int* pX, int* pY, int* range);
};
