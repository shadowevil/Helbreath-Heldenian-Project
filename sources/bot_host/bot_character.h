// bot_character.h: the bot's character as the server tells it (HH-0663): level, exp, stats, pools, hunger, side, bag, bank, spells
// and skills, kept up to date by character_parser from the same messages the client reads.

#pragma once

#include "bot_clock.h"
#include "bot_knowledge.h"
#include "net_constants.h"
#include "packet/packet_notify.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hb::bot_host
{

class game_data;

/// <summary>One bag or bank slot: the item's instance data, as PacketItemInstance carries it; item_id 0 is an empty slot.</summary>
/// <tags>item, bag, bank</tags>
struct item_slot
{
	int item_id = 0;
	std::uint64_t count = 0;
	int durability = 0;
	int color = 0;
	int special_value1 = 0;
	int special_value2 = 0;
	int custom_made = 0;
	int prefix_type = 0;
	int prefix_value = 0;
	int secondary_type = 0;
	int secondary_value = 0;
	int enchant_bonus = 0;
	bool equipped = false;   // bag only

	bool empty() const { return item_id <= 0; }
	static item_slot from_wire(const hb::net::PacketItemInstance& item);
};

/// <summary>A slot's prefix and secondary attribute with their values for a log line (HH-0770): " [Sharp 7, HittingProb 5]"; empty for a
/// plain item.</summary>
/// <tags>item, attributes, logs</tags>
std::string attribute_note(const item_slot& slot);

/// <summary>Whether two slots hold the same kind of item with the same attributes (HH-0770: the refused-item memories match by this).</summary>
/// <tags>item, attributes</tags>
bool same_item(const item_slot& a, const item_slot& b);

/// <summary>Whether a list of remembered items holds one like this slot (same_item).</summary>
/// <tags>item, attributes</tags>
bool remembered(const std::vector<item_slot>& items, const item_slot& slot);

/// <summary>The character: what the server last said about it. HP is written by the session (it times the logout wait from HP drops);
/// everything else by character_parser.</summary>
/// <tags>bot character, stats, inventory</tags>
/// <remarks>Maxima are not on the wire: they come from the server's formulas (game_data) whenever level or stats change. Hunger is
/// unknown (-1) until the first Hunger notify. The combat-mode flag is the init data's appearance.is_walking (unverified).</remarks>
struct bot_character
{
	int level = 0;                       // 0 until PlayerCharacterContents
	std::uint32_t exp = 0;               // progress into the current level; the next costs game_data::exp_to_next(level)
	int stat_points = 0;                 // unspent level-up points
	stat_block stats;
	int hp = 0;
	int mp = 0;
	int sp = 0;
	int max_hp = 0;
	int max_mp = 0;
	int max_sp = 0;
	int max_load = 0;
	int hunger = -1;
	std::string location;                // "NONE" (traveller), aresden, elvine, arehunter, elvhunter
	int pk_count = 0;                    // HH-0672: its criminal count (contents, PkPenalty; one off at each death); above 0 it is a PK
	std::optional<bool> combat_mode = false;   // nullopt: unknown until the server's next echo (bot_session::distrust_combat_mode)
	/// <summary>The combat mode for the CSV: 1 on, 0 off, -1 unknown.</summary>
	int combat_mode_code() const { return combat_mode ? (*combat_mode ? 1 : 0) : -1; }
	/// <summary>The combat mode for the logs: "on", "off" or "?".</summary>
	std::string_view combat_mode_text() const { return combat_mode ? (*combat_mode ? "on" : "off") : "?"; }
	std::optional<int> attack_delay;      // the server's own (stat snapshots: level-up, stat changes), for the weapon below
	int attack_delay_weapon = 0;          // the weapon equipped when attack_delay came (0: fists)
	int max_stat_value = 0;              // the server's cap per stat (contents)
	int max_level = 0;
	bool traveller_capped = false;       // TravelerLimitedLevel: exp is pinned until it joins a town
	std::array<item_slot, hb::shared::limits::MaxItems> bag{};
	std::vector<item_slot> bank;         // as the client lists it: a retrieved slot closes the gap
	// HH-0770: what the server refused this session, by item and attributes (the session writes these; a bag slot alone is forgotten once
	// the item moves, and a refused item would cycle through the bank or the drop on every errand)
	std::vector<item_slot> unequippable; // an equip the server refused (bot_session::note_landed_hit)
	std::vector<item_slot> undroppable;  // a drop the server refused (the slot still held the item after the errand dropped it)
	std::array<std::uint8_t, hb::shared::limits::MaxMagicType> magic_mastery{};
	std::array<std::uint8_t, hb::shared::limits::MaxSkillType> skill_mastery{};
	bool have_contents = false;          // PlayerCharacterContents came
	bool have_items = false;             // PlayerItemListContents came
	int gender = 0;                      // 1 male, 2 female (init data player_type 1-3, 4-6), as items' gender_requirement; 0 unknown
	int max_bank_items = 0;              // the server's bank size (contents); the client checks it before a deposit
	/// <summary>Critical strikes left (HH-0771): the contents' count (a byte), then every SuperAttackLeft notify (the server's own count,
	/// sent after the init data, a spent critical, a level-up and each refill up to level / 10, connection_monitor.cpp).</summary>
	int super_attack_left = 0;

	/// <summary>The last shop list the server sent (0x0FA31501): the keeper's npc config id and its stock in season, (item id, +N).</summary>
	int shop_npc = 0;
	std::vector<std::pair<int, int>> shop_items;
	int shop_replies = 0;
	/// <summary>The last repair quote (RepairItemPrice): the bag slot and its price.</summary>
	int repair_quote_slot = -1;
	int repair_quote_price = 0;
	int repair_quotes = 0;

	// Refusals and answers a planner reacts to, counted since login
	int cannot_carry = 0;
	int not_enough_gold = 0;
	int settings_failed = 0;
	int civil_refused = 0;               // ResponseCivilRight code 0 (HH-0665)
	int study_failed = 0;                // a study the tower refused (its notices: the server sends no MagicStudyFail)
	int spells_interrupted = 0;          // SpellInterrupted: a hit cut a cast off, and the server refuses its release (HH-0668)
	int mp_falls = 0;                    // Mp notifies lower than the last: a cast paid its mana
	int items_sold = 0;
	int items_obtained = 0;              // ItemObtained notifies (a pickup, a level-up's gold, a reward)
	int items_used = 0;                  // ItemDepletedEraseItem answering a use (HH-0666)
	int uses_refused = 0;                // set_item_count use_refused: the use would do nothing and the item stays (d-131)
	int recalls_refused = 0;             // the notice notice.recall.restricted (hit in the last 10 s, or a map that forbids it)
	// Town errands (HH-0667)
	int items_bought = 0;                // ItemPurchased: one per unit bought
	int cannot_sell = 0;                 // CannotSellItem
	int cannot_repair = 0;               // CannotRepairItem
	int items_repaired = 0;              // ItemRepaired
	int items_banked = 0;                // ItemToBank of a new bank item (a deposit)
	int retrieves = 0;                   // ResponseRetrieveItem confirmed
	int retrieves_refused = 0;           // ResponseRetrieveItem rejected
	int skills_trained = 0;              // SkillTrainSuccess (a manual read)
	// William's paid teleport (HH-0669)
	std::vector<int> teleport_offers;    // the teleport ids of the last ResponseTeleportList (empty: a Reject, nothing offered)
	int teleport_lists = 0;              // ResponseTeleportList answers
	int charged_refused = 0;             // ResponseChargedTeleport Reject
	int charged_refusal = 0;             // its reason (1 level, 2 hunter, 3 neutral, 4 criminal, 5 side, 6 gold, 7 heldenian)

	/// <summary>Poisoned as the server last said (HH-0666): MagicEffectOn/Off for poison and the poison notices; a death clears it.
	/// Unknown at login until the first poison tick's notice.</summary>
	bool poisoned = false;
	/// <summary>Frozen and invisible as the server last said (HH-0675): MagicEffectOn/Off for Ice (slower steps, action_timing.h) and
	/// Invisibility (the bot walks); a death clears both.</summary>
	bool frozen = false;
	bool invisible = false;
	/// <summary>The protection on it (HH-0668): MagicEffectOn Protect's kind (1 arrows, 2 and 5 magic, 3 and 4 the defence shield), 0
	/// when none; MagicEffectOff and a death clear it.</summary>
	int protect_kind = 0;

	/// <summary>The gold carried: the counts of every Gold (item 90) slot.</summary>
	std::uint64_t gold() const;
	/// <summary>How many bag slots hold an item.</summary>
	int bag_used() const;
	/// <summary>How many bank slots hold an item (a banked notify can leave empty slots below its index).</summary>
	int bank_used() const;
	/// <summary>The bag slots marked equipped.</summary>
	std::vector<int> equipped_slots() const;
	/// <summary>How many spells it knows.</summary>
	int known_spells() const;
	/// <summary>aresden, elvine, or none for a traveller.</summary>
	std::string side() const;
	/// <summary>One line: level, exp, stats, pool, HP/MP/SP, hunger, gold, side, bag (id x count, * equipped), bank, spells, skills.</summary>
	std::string summary() const;
};

/// <summary>Keeps a bot_character up to date from the game messages it is fed, the way the client's handlers keep theirs.</summary>
/// <tags>bot character, parser, protocol</tags>
/// <remarks>Fed every game packet before the session's own handling. Each message is size-checked (PacketCast, and the item list's
/// three offsets as the client's init_item_list checks them); a short or malformed one is logged once for the whole host per message
/// type and ignored. New items go where the client puts them, so slot numbers match the server's: a stackable joins the slot that
/// already holds its id, anything else takes the first empty slot; a bulk gain never merges.</remarks>
class character_parser
{
public:
	character_parser(bot_character& character, const game_data& data, std::string account);

	/// <summary>Applies one game packet (header included); the messages it does not track are ignored.</summary>
	void apply(const char* data, std::size_t size);

private:
	void on_notify(std::uint16_t code, const char* data, std::size_t size);
	void on_character_contents(const char* data, std::size_t size);
	void on_item_list(const char* data, std::size_t size);
	void on_init_data(const char* data, std::size_t size);
	void on_civil_right(std::uint16_t code, const char* data, std::size_t size);
	void on_retrieve_item(std::uint16_t code, const char* data, std::size_t size);
	/// <summary>ResponseTeleportList: the ids William offers here (teleport_list_manager.cpp: a header with a count, then the entries).</summary>
	void on_teleport_list(std::uint16_t code, const char* data, std::size_t size);
	/// <summary>ResponseChargedTeleport: sent only as a refusal with its reason (a granted teleport answers with init data).</summary>
	void on_charged_teleport(std::uint16_t code, const char* data, std::size_t size);
	void on_mp(const char* data, std::size_t size);
	void on_sp(const char* data, std::size_t size);
	void on_exp(const char* data, std::size_t size);
	void on_stat_snapshot(std::uint16_t code, const char* data, std::size_t size);
	void on_level_up_points(const char* data, std::size_t size);
	void on_mastery_snapshot(const char* data, std::size_t size);
	void on_skill(const char* data, std::size_t size);
	/// <summary>SuperAttackLeft: the critical strikes left (notify_sender.cpp).</summary>
	void on_super_attack_left(const char* data, std::size_t size);
	void on_hunger(const char* data, std::size_t size);
	void on_magic_learned(const char* data, std::size_t size);
	void on_item_gained(const char* data, std::size_t size);
	void on_items_gained(const char* data, std::size_t size);
	void on_item_bought(const char* data, std::size_t size);
	void on_item_count(const char* data, std::size_t size);
	void on_item_depleted(const char* data, std::size_t size);
	void on_item_dropped(const char* data, std::size_t size);
	void on_item_given(const char* data, std::size_t size);
	void on_item_released(const char* data, std::size_t size);
	/// <summary>CurDurability: a worn item's durability now (a weapon loses 1 a landed hit, combat_manager.cpp attack_wear_weapon).</summary>
	void on_durability(const char* data, std::size_t size);
	/// <summary>ItemDurabilityEnd: the item broke (durability 0) and the server took it off.</summary>
	void on_item_broken(const char* data, std::size_t size);
	void on_item_banked(const char* data, std::size_t size);
	/// <summary>The shop list (0x0FA31501): kept whole, as the client's shop_manager reads it.</summary>
	void on_shop_contents(const char* data, std::size_t size);
	/// <summary>RepairItemPrice: the quote a repair confirm answers.</summary>
	void on_repair_quote(const char* data, std::size_t size);
	/// <summary>ItemRepaired: the slot (sent as item_id) is whole again; a broken weapon stays unequipped (client HandleItemRepaired).</summary>
	void on_item_repaired(const char* data, std::size_t size);
	/// <summary>SkillTrainSuccess: a manual set a skill (skill_manager.cpp train_skill_response).</summary>
	void on_skill_trained(const char* data, std::size_t size);
	/// <summary>MagicEffectOn/Off: poison (the server's poison and its cure, combat_manager.cpp, item_manager.cpp), Ice and Invisibility.</summary>
	void on_magic_effect(std::uint16_t code, const char* data, std::size_t size);
	/// <summary>Notify::Killed: a death clears poison, ice and invisibility, and takes one off the criminal count.</summary>
	void on_killed();
	/// <summary>PkPenalty: a crime raised its criminal count (HH-0672).</summary>
	void on_pk_penalty(const char* data, std::size_t size);
	/// <summary>NoticeMsg: the poison tick and cure notices (they also tell a bot that logged in poisoned) and the recall refusal.</summary>
	void on_notice(const char* data, std::size_t size);
	void on_item_positions(const char* data, std::size_t size);
	void on_counted(int& counter, const char* data, std::size_t size, std::uint16_t code);
	/// <summary>on_counted for a refusal the bot's own judgement should have avoided (no gold, too heavy, not sellable): also a bot_bug
	/// refusal for the report detector (bot_reports.h note_refusal).</summary>
	void on_refused(int& counter, const char* data, std::size_t size, std::uint16_t code, std::string_view reason);

	/// <summary>Puts a gained item where the client would: into its stack, else the first empty slot; -1 when the bag is full.</summary>
	int place(const item_slot& item, bool may_merge);
	void erase_slot(int index);
	void update_maxima();
	/// <summary>Logs that a message could not be read, once per message type for the whole host.</summary>
	void malformed(std::uint32_t msg_id, std::uint16_t code, std::size_t size);

	static constexpr bot_time level_up_gold_window_ms = 3000;

	bot_character& m_character;
	const game_data& m_data;
	std::string m_account;   // a copy: a caller's temporary (the brain check's "brain-check") must not leave it dangling
	std::optional<bot_time> m_last_level_up_ms;   // a LevelUp whose gold has not been seen yet
};

} // namespace hb::bot_host
