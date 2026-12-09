// bot_session.h: one bot's life on the server: account, character, login, standing in the game, logout.

#pragma once

#include "bot_character.h"
#include "bot_config.h"
#include "bot_credentials.h"
#include "bot_exploit.h"
#include "bot_game_data.h"
#include "bot_knowledge.h"
#include "bot_navigator.h"
#include "bot_net.h"
#include "bot_social.h"
#include "bot_world_view.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hb::bot_host
{

/// <summary>What every session shares: the settings, the names, the secret, the network thread, the world it walks in, the game's
/// rules and the folder the brain files live in.</summary>
/// <tags>bot session, context</tags>
struct session_context
{
	const bot_config& config;
	const std::vector<std::string>& names;
	std::shared_ptr<const bot_secret> secret;
	net_service& net;
	navigation_world world;
	const game_data& data;
	std::filesystem::path knowledge_dir;
	const chat_book& chat;   // bot-chat.json (HH-0670)
};

/// <summary>One bot played through the player protocol, driven by update() on the main thread.</summary>
/// <tags>bot session, login, logout, state machine</tags>
/// <remarks>A login connection carries one message and is closed after its reply (msg_dispatch.cpp process_login_message), so login, account
/// creation, character creation and enter game each open their own. Then the game connection: RequestInitPlayer, RequestInitData, keepalives
/// once a second. Logout is what the client does: stand untouched, then close the game connection; the server saves the character
/// (forced_logout.cpp). In the game, navigation() walks and takes doors (HH-0653): give it a task, then watch its status() each tick.</remarks>
class bot_session
{
public:
	enum class state : std::uint8_t
	{
		idle,
		logging_in,             // a login-server request is out
		awaiting_init_player,   // the game connection is opening or RequestInitPlayer is out
		awaiting_init_data,
		in_game,
		logging_out,            // standing still until the idle time has passed
		done,
		failed,
	};

	/// <summary>A session for account number; a character it has to create spends its stats by build.</summary>
	bot_session(const session_context& context, int number, build_kind build);

	// The navigator's send callback holds this: a session never moves (hold many by std::unique_ptr)
	bot_session(const bot_session&) = delete;
	bot_session& operator=(const bot_session&) = delete;
	bot_session(bot_session&&) = delete;
	bot_session& operator=(bot_session&&) = delete;

	/// <summary>Starts the login: an account and a character are created first when they do not exist.</summary>
	void start();

	/// <summary>Handles what the network thread delivered, sends the keepalive and runs the timers.</summary>
	void update();

	/// <summary>Logs the bot out where it stands: in the game it cancels its task, waits for a step or teleport in flight, stands
	/// untouched for the idle time (counted again from any HP drop), then closes; before that it just stops. A death while waiting
	/// cancels the logout: the session is in_game again, and whoever asked must ask again.</summary>
	void request_logout();
	/// <summary>Whether it was hurt during the logout wait within window_ms of now and the mark is still standing (HH-0694): it stays
	/// until resume_after_hurt or the window lapses, so an attacker's entry arriving a tick after the HP notify is still seen.</summary>
	bool logout_hurt_pending(bot_time now, bot_time window_ms);
	/// <summary>Cancels the logout wait for a hit its task answers: in_game again; the task asks for the logout again later.</summary>
	void resume_after_hurt();

	/// <summary>Closes the session at once, as a failure: for a bot that keeps throwing even while it logs out (HH-0663 isolation).</summary>
	void abandon(const std::string& why);

	state current_state() const { return m_state; }
	bool finished() const { return m_state == state::done || m_state == state::failed; }
	const std::string& account() const { return m_account; }
	const std::string& character_name() const { return m_character; }
	/// <summary>Why the session failed; empty unless the state is failed.</summary>
	const std::string& failure_reason() const { return m_failure; }
	/// <summary>Whether this session created the character it plays.</summary>
	bool created_character() const { return m_created_character; }

	/// <summary>The character as the server last told it (bot_character.h).</summary>
	const bot_character& character() const { return m_stats; }

	/// <summary>Marks this session's bot as an exploit finder (HH-0757); set by the population at login.</summary>
	void set_probe_role(bool finder) { m_probe_role = finder; }
	/// <summary>Whether the game server admitted this session's connection with bots.allow_probes on (the bot handshake, HH-0757).</summary>
	bool server_allows_probes() const { return m_game && m_game->probes_allowed(); }
	/// <summary>The probe gate (probe_send_allowed): exploit.enabled, a finder, in the game, and the server allowed probes.</summary>
	bool probes_allowed() const;
	/// <summary>Sends one message as it is, for an exploit probe; false and nothing sent when probes_allowed() is false or the message is
	/// empty or too long. The only raw send outside the session's own requests.</summary>
	bool send_probe(std::span<const char> message);
	/// <summary>Every game message the server sends goes to tap as well, after the session has read it (the probe runner's replies).</summary>
	void set_probe_tap(std::function<void(std::span<const char>)> tap) { m_probe_tap = std::move(tap); }
	/// <summary>Closes the game connection now, with no logout wait, and ends the session as done (HH-0780: a disconnect probe's own close;
	/// the population logs the bot in again as after any logout). False, and nothing closed, outside the game.</summary>
	bool close_at_once(std::string_view why);
	/// <summary>Whether close_at_once ended this session (no logout: its place is the probe's, not a building's).</summary>
	bool closed_at_once() const { return m_closed_at_once; }
	/// <summary>login.double_enter (HH-0780): opens a second game connection to the game port this session entered on and binds the same
	/// character with RequestInitPlayer, as the first did. False when not in the game, the probe gate is shut, or one is open already.</summary>
	bool open_second_entry();
	/// <summary>How the second game connection stands; none when it was never opened or was closed by close_second_entry.</summary>
	second_entry::type second_entry_state() const { return m_second_state; }
	/// <summary>Closes the second game connection, if any (the session's end closes it too).</summary>
	void close_second_entry();
	/// <summary>The game's rules (world.db items, the stat formulas).</summary>
	const game_data& data() const { return m_context.data; }
	/// <summary>The character's hit points as the server last told them (init data, character contents, steps, HP notifies).</summary>
	int hp() const { return m_stats.hp; }
	/// <summary>The character's level from PlayerCharacterContents and level-ups; 0 before it came.</summary>
	int level() const { return m_stats.level; }
	/// <summary>When the hit points last went down (bot clock); nullopt when they never did.</summary>
	std::optional<bot_time> last_hp_drop_ms() const { return m_last_hp_drop_ms; }
	/// <summary>The last HP drops (HH-0702): each fall's size and time, poison ticks included (an HP notify names no cause).</summary>
	const damage_ring& hp_drops() const { return m_hp_drops; }
	/// <summary>Killed and not yet restarted; the session sends RequestRestart on its own.</summary>
	bool dead() const { return m_dead; }
	int deaths() const { return m_deaths; }
	/// <summary>The map and tile the session closed on (set when it logs out).</summary>
	const std::string& logout_map() const { return m_logout_map; }
	/// <summary>How long the bot stood untouched before it closed, in milliseconds.</summary>
	bot_time logout_stood_ms() const { return m_logout_stood_ms; }

	/// <summary>Walking and doors; tasks may be given while the state is in_game.</summary>
	navigator& navigation() { return m_nav; }
	const navigator& navigation() const { return m_nav; }

	/// <summary>Asks the server to switch combat (war) mode on or off (CommandCommon ToggleCombatMode, a toggle with no reply of its
	/// own). The character's flag changes only on the server's echo of the bot's own state; until then the mode is requested, and a
	/// request with no echo after toggle_spacing_ms is sent again. Nothing is sent when the flag already reads the wanted mode, outside
	/// the game, while dead, or within toggle_spacing_ms of the last toggle (the echo may still be coming).</summary>
	/// <returns>True when a toggle went out.</returns>
	bool set_combat_mode(bool on);
	/// <summary>Stops trusting the flag (a target took no damage from a run of swings): the mode becomes unknown and any request is
	/// dropped, so the next set_combat_mode (on or off) toggles once and the server's echo settles the real mode.</summary>
	void distrust_combat_mode();
	/// <summary>Equips a bag slot's item with the client's equip request and marks it in the bag at once, as the client does
	/// (inventory_manager.cpp): whatever it displaces (the same position; a two-hander and the hands; a full-body robe and the armour
	/// pieces) is unmarked too, since the server releases those without a word (equip_item_handler's release_item_handler(..., false)).
	/// False when not in the game or the slot is empty.</summary>
	/// <remarks>The server sends nothing on success, and nothing for most refusals either (item_manager.cpp equip_item_handler's
	/// early returns; client_common_handler.cpp drops its result); only a few send ItemReleased. So a weapon's mark is checked against
	/// wear: note_landed_hit takes it back, and remembers the slot and item as refused, when equip_confirm_hits landed hits bring no
	/// CurDurability. Armour has no such check: the caller checks the server's requirements first (bot_errands.h can_wear).</remarks>
	bool equip_item(int slot);
	/// <summary>One of the bot's own hits landed: confirms or refuses a pending weapon equip (see equip_item). A weapon that broke on that
	/// hit (durability 0, unequipped by ItemDurabilityEnd) was worn, so it confirms.</summary>
	void note_landed_hit();
	/// <summary>The bag slots whose item the server refused to equip this session (not tried again); a slot that now holds another
	/// item is not listed.</summary>
	std::vector<int> refused_equips() const;
	/// <summary>Asks for a shop's list as the client does when its shop opens (shop_manager.cpp): 0x0FA31500 with the keeper's npc config
	/// id. The answer is bot_character::shop_items.</summary>
	bool request_shop_contents(int npc_config_id);
	/// <summary>Buys quantity of an item (+made_plus) from the keeper npc_object_id, as the shop's buy button (dialog_box_shop.cpp):
	/// CommandCommon ReqPurchaseItem. The server answers each unit with ItemPurchased, or NotEnoughGold / CannotCarryMoreItem and stops.</summary>
	bool purchase_item(int item_id, int quantity, int made_plus, std::uint16_t npc_object_id);
	/// <summary>Sells up to 12 bag slots at once as the shop's sell list (dialog_box_sell_list.cpp): RequestSellItemList, unused entries
	/// index 0xFF (the client's -1, which the server skips). Each sale answers ItemSold, the item's removal and its gold.</summary>
	bool sell_items(const std::vector<std::pair<int, int>>& slots_and_amounts);
	/// <summary>Asks the blacksmith what a repair costs (ReqRepairItem with the keeper's object id); RepairItemPrice or CannotRepairItem answers.</summary>
	bool repair_quote(int slot, std::uint16_t npc_object_id);
	/// <summary>Confirms the quoted repair (ReqRepairItemConfirm); ItemRepaired, NotEnoughGold or CannotRepairItem answers.</summary>
	bool repair_confirm(int slot);
	/// <summary>Gives amount of a bag slot to an NPC or player (GiveItemToChar): a deposit when the target is the warehouse keeper
	/// (config 58); answered by GiveItemFinEraseItem (or set_item_count for part of a stack) and ItemToBank. Never to a shopkeeper:
	/// the server drops what it is given on the floor (item_manager.cpp give_item_handler).</summary>
	bool give_item(int slot, int amount, std::uint16_t target_object_id);
	/// <summary>Takes a bank slot back as the bank window does (dialog_box_bank.cpp): RequestRetrieveItem, msg_type Confirm, the whole slot.
	/// ResponseRetrieveItem Confirm or Reject answers, or CannotCarryMoreItem when it is too heavy.</summary>
	bool retrieve_item(int bank_slot);
	/// <summary>Takes off a worn item as the client's unequip does (CommandCommon ReleaseItem with the slot): the server answers
	/// ItemReleased, which unmarks it; it says nothing when the item was not worn there (item_manager.cpp release_item_handler).</summary>
	bool release_item(int slot);
	/// <summary>Drops an unworn bag slot at its feet, the whole stack, as the client's drop does (CommandCommon ItemDrop with the slot and
	/// amount, HH-0770): the server answers DropItemFinEraseItem, which empties the slot (item_manager.cpp drop_item_handler).</summary>
	bool drop_item(int slot);
	/// <summary>Remembers a drop the server refused (HH-0770: the slot still held the item after the errand's drop), so judge_bag keeps it
	/// rather than dropping it on every errand.</summary>
	void note_refused_drop(const item_slot& item);
	/// <summary>Unmarks a worn item the server did not answer a release for: it was not worn there (a silent equip refusal).</summary>
	void drop_equip_mark(int slot);
	/// <summary>Releases a spell after its precast as the client's click does (player_controller.cpp point_command_handler): CommandCommon
	/// Magic, PacketRequestCastMagic with the aimed tile, the spell and the object under the cursor (the server snaps the aim to it). The
	/// server answers a paid cast with Mp, a fizzle with a MagicFailed event, a refusal with nothing.</summary>
	bool cast_magic(tile_pos target, int magic_id, std::uint16_t target_object_id);
	/// <summary>Learns a spell at the wizard tower as its magic shop does: CommandCommon ReqStudyMagic with the spell's id. The server
	/// answers MagicStudySuccess, or its refusal notices (bot_character::study_failed); nothing for a spell already known.</summary>
	bool study_magic(int magic_id);
	/// <summary>True only the first time in a session: for the once-a-session "no usable weapon" line.</summary>
	bool first_no_weapon_notice() { return !std::exchange(m_no_weapon_noted, true); }
	static constexpr bot_time toggle_spacing_ms = 2000;

	/// <summary>Spends level-up points as the client's stat window does on OK: one LevelUpSettings (0x11A01000, msg_type 0) with the
	/// points added to each stat. The server answers LevelUpPoints then SettingSuccess (a stat snapshot) or SettingFailed, and says
	/// nothing when it ignores it (not yet in the game). False when not in the game, dead, or nothing is added.</summary>
	bool send_level_up_settings(const stat_block& added);
	/// <summary>Asks for citizenship as the city hall menu does: RequestCivilRight (0x0FC9420E) header only, msg_type Confirm. The
	/// caller checks the map first (citizenship_refusal). False when not in the game or dead.</summary>
	bool request_civil_right();
	/// <summary>Asks the city hall's paid teleporter for its list as the city hall menu's teleport link does (HH-0669): RequestTeleportList
	/// with the NPC's name ("William"), msg_type 0. ResponseTeleportList answers (bot_character::teleport_offers). False when not in the
	/// game or dead.</summary>
	bool request_teleport_list(std::string_view npc_name);
	/// <summary>Buys a listed teleport as the menu's destination click does: RequestChargedTeleport with its id, msg_type 0. Granted, it
	/// comes as init data on the destination (no auth step, teleport_list_manager.cpp); refused, ResponseChargedTeleport Reject with the
	/// reason. False when not in the game or dead.</summary>
	bool request_charged_teleport(int teleport_id);
	/// <summary>Uses a bag item as the client does for a potion, food or scroll (dialog_box_inventory.cpp, screen_on_game_hotkeys.cpp):
	/// CommandCommon ReqUseItem with the slot, target 0,0 and dest_item_index -1. False when not in the game, dead or the slot is empty.</summary>
	/// <remarks>The server drops a use sooner than 100 ms after the last with no reply (d-076); otherwise it answers with
	/// ItemDepletedEraseItem (spent) or set_item_count use_refused (kept, d-131). A recall scroll's teleport comes as init data
	/// (teleport_handler.cpp request_teleport_handler: no auth step). The caller paces its uses (survival_guard).</remarks>
	bool use_item(int slot);
	/// <summary>What the server said about chat, the party and trades (HH-0670); bot_social reads and drains it.</summary>
	social_inbox& social() { return m_social; }
	const social_inbox& social() const { return m_social; }
	/// <summary>Says a line as the client's chat box does (CommandChatMsg: the bare header, then the NUL-terminated text): local chat,
	/// a shout with its "!", or a slash command such as /to. Cut to max_chat_bytes. False when not in the game, dead or empty.</summary>
	bool send_chat(std::string_view text);
	/// <summary>Asks to join the named player's party (CommandCommon RequestPartyInvite): the player is asked, and leads if yes.</summary>
	bool request_party(std::string_view name);
	/// <summary>Answers a QueryJoinParty (CommandCommon RequestAcceptJoinParty, 1 yes, 0 no); a yes makes the bot the leader.</summary>
	bool answer_party(bool accept);
	/// <summary>Leaves the party, or withdraws a pending ask (CommandCommon RequestPartyLeave, header only).</summary>
	bool leave_party();
	/// <summary>Adds a bag slot's item to the open trade (CommandCommon set_exchange_item); false when the slot is empty or worn.</summary>
	bool offer_exchange_item(int slot, int amount);
	/// <summary>Confirms the open trade at the offer revision the bot valued (CommandCommon confirm_exchange_item).</summary>
	bool confirm_exchange(std::uint32_t offer_revision);
	/// <summary>Cancels the open trade (CommandCommon cancel_exchange_item, header only).</summary>
	bool cancel_exchange();

	/// <summary>Where and by whom the bot was last killed, taken when the Killed notify came (the restart moves it 3 s later).</summary>
	struct death_note
	{
		std::string killer;   // the NPC's localization key (npc.giant_ant.name) or a player's name; "unknown" when neither came
		std::string map;
		tile_pos tile;
		int level = 0;
		bool by_player = false;   // HH-0672: the notify named a player, not an NPC key
	};
	const std::optional<death_note>& last_death() const { return m_last_death; }
	/// <summary>Init data while already in the game: a door, a recall, a restart, a force recall (HH-0666: a recall to the same map is seen
	/// by this count moving, not by the map name).</summary>
	int placements() const { return m_placements; }
	/// <summary>The server's base stat value (ServerConfigUpdate at login); 10, the server's default, before it came.</summary>
	int base_stat() const { return m_have_stat_rules ? m_base_stat : default_base_stat; }
	static constexpr int default_base_stat = 10;
	/// <summary>The server's creation stat points (ServerConfigUpdate at login); nullopt before it came.</summary>
	std::optional<int> creation_points() const { return m_have_stat_rules ? std::optional<int>(m_creation_points) : std::nullopt; }

private:
	enum class login_request : std::uint8_t
	{
		login,
		create_account,
		create_character,
		enter_game,
	};

	void send_login_request(login_request request);
	/// <summary>The request's bytes; empty when it cannot be built (the session has failed).</summary>
	std::vector<char> build_login_request(login_request request);
	void pump_login_link();
	void on_login_packet(const char* data, std::size_t size);
	void on_login_reply(std::uint16_t code, const char* data, std::size_t size);
	void on_account_reply(std::uint16_t code, const char* data, std::size_t size);
	void on_create_character_reply(std::uint16_t code, const char* data, std::size_t size);
	void on_enter_game_reply(std::uint16_t code, const char* data, std::size_t size);

	void pump_game_link();
	/// <summary>The second game connection's events: the bind once admitted, then its answer or its close.</summary>
	void pump_second_entry();
	/// <summary>RequestInitPlayer for this character, as the client binds a game connection.</summary>
	std::vector<char> bind_request() const;
	void on_game_packet(const char* data, std::size_t size);
	void on_init_player(std::uint16_t code);
	/// <summary>ResponseInitData: the first after login enters the game; later ones (a teleport) go to the navigator.</summary>
	void on_init_data(const char* data, std::size_t size);
	/// <summary>The server's echo of the bot's own war mode: the flag takes it, and a request it answers is done.</summary>
	void on_own_war_mode(bool on);
	void on_notify(std::uint16_t code, const char* data, std::size_t size);
	/// <summary>PlayerCharacterContents: the HP baseline (the parser takes the rest).</summary>
	void on_character_contents(const char* data, std::size_t size);
	/// <summary>ResponseMotion: a step's HP, then the navigator.</summary>
	void on_motion_reply(std::uint16_t code, const char* data, std::size_t size);
	/// <summary>Notify::Hp: the server's HP update (regeneration, poison and other damage with no motion reply).</summary>
	void on_hp_notify(const char* data, std::size_t size);
	/// <summary>Notify::Killed: logs the killer, stops the task, cancels a logout, and schedules RequestRestart.</summary>
	void on_killed(const char* data, std::size_t size);
	/// <summary>Records the hit points; a drop restarts the logout wait. A baseline (init data, contents) never counts as a drop.</summary>
	void set_hp(int hp, bool baseline);
	/// <summary>Sends RequestRestart once the restart delay has passed, again if no init data answers it.</summary>
	void update_death(bot_time now);
	/// <summary>Closes the connection once nothing is in flight and the bot has stood untouched for the idle time.</summary>
	void update_logout(bot_time now);
	void send_init_data_request();
	void send_keepalive();
	void send_game(const void* data, std::size_t size);

	/// <summary>Ends the session as failed; logged as a warning when transient (the host retries after its back-off), else as an error.</summary>
	void fail(const std::string& why, bool transient = false);
	void enter_state(state next);
	std::string state_name() const;
	char random_key();

	const session_context& m_context;
	std::string m_account;
	std::string m_password;   // never logged
	std::string m_character;
	build_kind m_build;
	bool m_created_character = false;
	std::size_t m_name_index = 0;
	std::size_t m_name_stride = 1;   // step through the names on name_taken, different per account
	int m_name_attempts = 0;
	std::mt19937 m_random;

	std::unique_ptr<net_link> m_login;
	std::unique_ptr<net_link> m_game;
	bool m_probe_role = false;                                  // an exploit finder (HH-0757)
	std::function<void(std::span<const char>)> m_probe_tap;     // the probe runner's copy of each game message
	int m_game_port = 0;                                        // the game port the enter-game reply named
	std::unique_ptr<net_link> m_second;                         // login.double_enter's second game connection (HH-0780)
	second_entry::type m_second_state = second_entry::none;
	bool m_closed_at_once = false;   // close_at_once ended it (a disconnect probe), not a logout

	state m_state = state::idle;
	bot_time m_state_since_ms = 0;
	login_request m_request = login_request::login;
	std::vector<char> m_pending_request;   // sent once the login connection is admitted
	int m_login_steps = 0;
	bool m_force_login = false;
	bool m_clock_skew_retried = false;
	std::int32_t m_window_offset = 0;

	// From ServerConfigUpdate, which the login server sends before its reply: the character creation stat rules
	int m_base_stat = 0;
	int m_max_creation_stat = 0;
	int m_creation_points = 0;
	bool m_have_stat_rules = false;

	navigator m_nav;
	bot_time m_last_keepalive_ms = 0;
	bot_time m_logout_idle_ms = 0;
	std::string m_failure;
	std::string m_logout_map;
	bot_time m_logout_stood_ms = 0;

	// The character as the server reports it: HP written by set_hp, the rest by the parser
	bot_character m_stats;
	character_parser m_parser;
	social_inbox m_social;
	bool m_have_hp = false;
	std::optional<bot_time> m_last_hp_drop_ms;
	damage_ring m_hp_drops;
	bool m_logout_hurt = false;   // hurt during the logout wait, not yet answered or lapsed
	bot_time m_logout_hurt_ms = 0;   // when
	bool m_no_weapon_noted = false;
	/// <summary>An equip waiting for its first wear: the slot, its durability then, and the landed hits since.</summary>
	struct equip_watch
	{
		int slot = -1;
		int durability = 0;
		int landed = 0;
	};
	static constexpr int equip_confirm_hits = 3;   // CurDurability follows the hit's damage entry, so allow a few
	std::optional<equip_watch> m_equip_watch;
	std::vector<std::pair<int, int>> m_refused_equips;   // (bag slot, item id) the server would not equip
	bool m_dead = false;
	int m_deaths = 0;
	std::optional<death_note> m_last_death;
	int m_placements = 0;
	bot_time m_restart_at_ms = 0;   // when the next RequestRestart goes out while dead
	std::optional<bot_time> m_last_toggle_ms;   // the last ToggleCombatMode sent
	std::optional<bool> m_combat_requested;     // the mode a toggle asked for, until the echo shows it
};

} // namespace hb::bot_host
