#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>

#include "direction_helpers.h"
#include "packet/packet_notify.h"
using hb::shared::direction::direction;

struct DropTable;
class CGame;
class CItem;
struct ShopData;
namespace hb::net { struct PacketItemInstance; }

class ItemManager
{
public:
	ItemManager() = default;
	~ItemManager() = default;

	void set_game(CGame* game) { m_game = game; }

	bool send_client_item_configs(int client_h);
	const DropTable* get_drop_table(int id) const;
	void clear_item_config_list();
	/// <summary>True when the item ID identifies a loaded item config.</summary>
	bool item_config_exists(int item_id) const;
	bool init_item_attr(CItem* item, const char* item_name);
	bool init_item_attr(CItem* item, int item_id);
	/// <summary>Makes the item with a +N; false (logged when the item cannot be made with it) when it cannot.</summary>
	bool init_item_attr(CItem* item, int item_id, int made_plus);

	void adjust_rare_item_value(CItem* item);
	static bool is_merien_upgradable(const CItem& item, int route);
	static int merien_durability_route(const CItem& item);
	static constexpr int merien_max_level = 10;
	/// <summary>Where a Xelima stone stops, the +N the weapon was made with counted in; manufactured weapons too (d-117).</summary>
	static constexpr int max_stone_plus = 7;
	/// <summary>What a Hero's Combatant Cape costs, in enemy kills (d-111). The client shows it from its own constant.</summary>
	static constexpr int hero_combatant_cape_kills = 500;
	/// <summary>True for the four hero capes, which no upgrade accepts (d-111).</summary>
	static bool is_hero_cape(int item_id);
	/// <summary>True for the hero armor pieces, which no upgrade accepts (HH-0529). Kept out of is_merien_upgradable: a piece upgraded before keeps its level and durability when it is loaded.</summary>
	static bool is_hero_armor(int item_id);
	bool generate_item_attributes(CItem* item);
	int roll_attribute_value(int min_val, int max_val);

	/// <param name="load_judged">The caller has judged the load, so the item is taken whatever it weighs.</param>
	bool add_item(int client_h, CItem* item, char mode, bool load_judged = false);
	bool add_client_item_list(int client_h, CItem* item, int* del_req, bool load_judged = false);
	int add_client_bulk_item_list(int client_h, int item_id, int amount, int made_plus = 0);
	void release_item_handler(int client_h, short item_index, bool notice);
	int set_item_count(int client_h, int item_index, uint64_t count);
	int set_item_count_by_id(int client_h, short item_id, uint64_t count);
	uint64_t get_item_count_by_id(int client_h, short item_id);
	int get_item_space_left(int client_h);
	void set_item_pos(int client_h, char* data, std::size_t msg_size);
	int get_item_weight(CItem* item, int count);
	bool copy_item_contents(CItem* original, CItem* copy);
	bool check_item_receive_condition(int client_h, CItem* item);
	int send_item_notify_msg(int client_h, uint16_t msg_type, CItem* item, int v1);
	/// <summary>The protocol 5 instance payload of one item: what the client cannot read from its item config.</summary>
	/// <tags>item, packet, protocol</tags>
	static hb::net::PacketItemInstance item_instance_of(const CItem& item);
	/// <summary>ItemToBank (PacketNotifyItemBanked): the item in bank slot bank_index, new or a refresh of the slot.</summary>
	/// <tags>bank, warehouse, item, notify</tags>
	int send_item_banked(int client_h, int bank_index, CItem* item, bool is_new);

	void use_item_handler(int client_h, short item_index, short dX, short dY, short dest_item_id);
	void item_deplete_handler(int client_h, short item_index, bool is_use_item_result);
	bool deplete_dest_type_item_use_effect(int client_h, int dX, int dY, short item_index, short dest_item_id);
	int calculate_use_skill_item_effect(int owner_h, char owner_type, char owner_skill, int skill_num, char map_index, int dX, int dY);
	bool plant_seed_bag(int map_index, int dX, int dY, int item_effect_value1, int item_effect_value2, int client_h);

	bool equip_item_handler(int client_h, short item_index, bool notify = true);
	/// <summary>Recomputes what depends on the stats after one changed: the item effects (which lower HP, MP and SP to the maximums), the worn items' requirements and the swing delay.</summary>
	/// <tags>stats, equipment, swing speed</tags>
	void apply_stat_change(int client_h);
	void validate_equipped_items(int client_h);
	void calc_total_item_effect(int client_h, int equip_item_id, bool notify = true);
	void check_unique_item_equipment(int client_h);
	char check_hero_item_equipped(int client_h);
	int get_arrow_item_index(int client_h);
	void calculate_ssn_item_index(int client_h, short weapon_index, int value);

	void drop_item_handler(int client_h, short item_index, int amount, const char* item_name, bool by_player = true);
	int client_motion_get_item_handler(int client_h, short sX, short sY, direction dir);

	void give_item_handler(int client_h, short item_index, int amount, uint16_t object_id);
	void exchange_item_handler(int client_h, short item_index, int amount, uint16_t object_id);
	/// <summary>Offers an item in the open trade; a refusal releases the client's slot, and only a frozen or doubled offer cancels the trade.</summary>
	void set_exchange_item(int client_h, int item_index, int amount);
	/// <summary>Records and shows the offer. False when it was refused or the trade was cancelled.</summary>
	bool take_exchange_offer(int client_h, int item_index, int amount);
	/// <summary>Returns whether the socket accepted the unchanged count that unlocks the slot after a refusal.</summary>
	bool release_client_slot(int client_h, int item_index, hb::net::item_count_reply::type reply = hb::net::item_count_reply::released);
	void refuse_item_use(int client_h, int item_index);
	void note_unknown_use(int client_h, int item_index);
	void end_invisibility(int client_h);
	void confirm_exchange_item(int client_h, uint32_t offer_revision);
	void cancel_exchange_item(int client_h);
	void clear_exchange_status(int to_h);

	/// <summary>Whether the character may put one more item in the bank: inside a warehouse and below gameplay.max_bank_items.</summary>
	/// <tags>bank, warehouse, deposit, cap</tags>
	/// <remarks>A bank already at or over the cap (it was lowered) keeps its items and gives them out; it only takes no more.</remarks>
	bool can_bank_item(int client_h) const;
	bool set_item_to_bank_item(int client_h, CItem* item);
	bool set_item_to_bank_item(int client_h, short item_index);
	void request_retrieve_item_handler(int client_h, char* data, std::size_t msg_size);
	/// <summary>Answers a withdrawal with Reject; the client's bank dialog waits for an answer to every request.</summary>
	/// <tags>bank, retrieve item, reject</tags>
	void reject_retrieve(int client_h);

	void request_purchase_item_handler(int client_h, int num, int item_id, int made_plus, uint16_t npc_object_id);
	void request_sell_item_list_handler(int client_h, char* data, std::size_t msg_size);
	void req_sell_item_handler(int client_h, char item_id, int num, uint16_t npc_object_id);
	void req_sell_item_confirm_handler(int client_h, char item_id, int num);

	void req_repair_item_handler(int client_h, char item_id, uint16_t npc_object_id);
	void req_repair_item_cofirm_handler(int client_h, char item_id);
	void request_repair_all_items_handler(int client_h);
	void request_repair_all_items_confirm_handler(int client_h);

	void build_item_handler(int client_h, char* data, std::size_t msg_size);

	bool check_is_item_upgrade_success(int client_h, int item_index, int som_h, bool bonus = false);
	/// <summary>Finds an upgrade stone that is not offered in an exchange; stone_index is -1 when the player has none. False, with reason 2 sent, when every one is offered.</summary>
	bool select_upgrade_stone(int client_h, short stone_id, int& stone_index);
	/// <summary>Makes a manufactured bar or coal 100% pure for one Merien stone, as 3.82; a refusal takes nothing (d-114).</summary>
	void purify_material(int client_h, int item_index);
	/// <summary>Raises an angelic pendant one level for majestic points: 70% success, a failed roll costs one point and never the pendant. Refused while the player holds a Xelima or Merien stone (3.82, d-123).</summary>
	void upgrade_angelic_pendant(int client_h, int item_index);
	/// <summary>The item an upgrade turns into, bound to the player. Null when item_id has no config.</summary>
	std::unique_ptr<CItem> make_upgraded_item(int client_h, int item_id, int stone_level);
	/// <summary>Puts the replacement in the slot, freeing the old item, and tells the client.</summary>
	void replace_upgraded_item(int client_h, int item_index, std::unique_ptr<CItem> replacement);
	void request_item_upgrade_handler(int client_h, int item_index);

	void get_hero_mantle_handler(int client_h, int item_id);

	void req_create_slate_handler(int client_h, char* data, std::size_t msg_size);
	void set_slate_flag(int client_h, short type, bool flag);

	bool item_log(int action, int client_h, char* name, CItem* item);
	bool item_log(int action, int give_h, int recv_h, CItem* item, bool force_item_log = false);
	bool check_good_item(CItem* item);

	void lotery_handler(int client_h);
	void get_angel_handler(int client_h, char* data, std::size_t msg_size);

private:
	struct item_count_update
	{
		int weight;
		bool reply_accepted;
	};

	/// <summary>Updates a bag slot and reports its unit weight and acceptance of a nonzero count reply.</summary>
	item_count_update set_item_count_and_report(int client_h, int item_index, uint64_t count);
	bool is_stocked_by(int npc_h, short item_id, int made_plus) const;
	void log_purchase_refusal(int client_h, const char* reason, int item_id, int made_plus, int num);
	uint32_t update_exchange_revision(int client_h, int peer_h);
	void reset_exchange_offers(int client_h);
	void record_exchange_offer(int client_h, int item_index, int amount);
	bool is_offered_in_exchange(int client_h, int item_index) const;
	int64_t carried_load(int client_h);
	bool refuse_sale_for_load(int client_h, int item_index, int num, int price);
	bool refuse_trade_for_load(int giver_h, int receiver_h, int offered_index, int amount, bool tell_receiver);
	bool is_worn_strength_pendant(int client_h, int item_index) const;
	bool sale_gold_has_room(int client_h, int item_index, int num) const;
	std::optional<int> judge_sale(int client_h, int item_index, int num);
	static int sale_price(const CItem& item, int num, bool neutral);
	bool exchange_offers_intact(int client_h) const;
	bool exchange_vacates_slot(int client_h, int item_index) const;
	int exchange_slots_vacated(int client_h) const;
	int exchange_slots_needed(int giver_h, int receiver_h, bool receiver_offers_leave_first) const;

	uint32_t m_last_exchange_revision{};
	CGame* m_game = nullptr;
};
