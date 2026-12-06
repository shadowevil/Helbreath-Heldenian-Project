#pragma once
#include "dialog_box.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace hb::client
{
	class kit_dialog;

	/// <summary>One player of the /online list as the server sent it. The detail fields are set only when the list has
	/// the GM detail (a GM in GM mode asked; the server decides).</summary>
	/// <tags>online list, game master</tags>
	struct online_player
	{
		std::string name;
		std::uint8_t side = 0;          // 0 Traveller, 1 Aresden, 2 Elvine
		bool gm_tag = false;            // the GM tag is drawn before the name
		bool admin_invisible = false;   // an admin-invisible GM (only a GM viewer is ever sent one)
		bool detail_pending = false;    // added by a delta to a list with GM detail: the next snapshot brings it
		std::string map_name;
		int x = 0;
		int y = 0;
		int hp = 0;
		int mp = 0;
		int sp = 0;
		int max_hp = 0;
		int max_mp = 0;
		int max_sp = 0;
		int level = 0;
		int str = 0;
		int intel = 0;
		int vit = 0;
		int dex = 0;
		int mag = 0;
		int charisma = 0;
	};
}

/// <summary>The /online list: a wide dialog with the online players in three columns, Aresden left, Traveller in the
/// middle and Elvine right, each with its count and its own scrollbar.</summary>
/// <tags>online list, dialog, game master, teleport</tags>
/// <remarks>With the GM detail, hovering a name shows its detail in a tooltip, and clicking it opens a modal box over the
/// list asking whether to teleport there with /goto. The list is a cache: it stays, kept current by the live updates,
/// after the dialog closes, and a /online typed within the server's cooldown reopens it without asking the server.</remarks>
class DialogBox_OnlineList : public IDialogBox
{
public:
	DialogBox_OnlineList(CGame* game);
	~DialogBox_OnlineList() override = default;

	void on_draw() override;
	bool on_click() override;
	PressResult on_press() override;
	bool on_enable(int type, int64_t v1, int v2, std::string_view string) override;

	/// <summary>Takes one OnlineList page: a first page starts the list over, and the last one replaces the cached list
	/// with it and schedules the next refresh refresh_ms later (the server's cooldown). Returns true when the list is
	/// complete.</summary>
	/// <tags>online list, paging, auto refresh</tags>
	bool receive_page(bool first_page, bool last_page, bool detail, std::uint32_t refresh_ms,
		std::vector<hb::client::online_player> players);

	/// <summary>Applies one live update to the cached list, open or closed: op is an online_delta_op (joined, left,
	/// changed) for the player in entry, matched by name. Ignored before the first snapshot; the next snapshot is the full
	/// resync either way.</summary>
	/// <tags>online list, delta</tags>
	void apply_delta(std::uint8_t op, hb::client::online_player player);

	/// <summary>The local /online command: opens the dialog on the cached list when there is one (the dialogs are made
	/// anew for every session, Screen_OnGame::on_initialize, so it is always this session's), and
	/// returns true (nothing to send) while that list is younger than the server's cooldown. Returns false when the list
	/// must be asked for: with no cache (the answer then opens the dialog), or a stale one (shown meanwhile, replaced when
	/// the answer comes).</summary>
	/// <tags>online list, cache, slash command</tags>
	bool show_cached();

	/// <summary>Returns whether a typed /online with no cache is waiting for its list (to open the dialog), and clears
	/// it.</summary>
	/// <tags>online list, cache</tags>
	bool take_open_request();

	/// <summary>Closing ends the teleport question; the cached list stays.</summary>
	bool on_disable() override;

	/// <summary>While the dialog is open, quietly re-requests the list (/online, no chat line) once the server's cooldown
	/// has passed since the last list arrived, and closes the teleport question on Esc. A closed dialog gets no on_update,
	/// so the refresh stops with it.</summary>
	/// <tags>online list, auto refresh, modal, escape</tags>
	void on_update() override;

	/// <summary>Draws the hovered player's GM detail in the tooltip look: the name (with the GM tag) as the title, level
	/// and side, map and position, the vitals and the stats as aligned columns.</summary>
	/// <tags>online list, tooltip, game master</tags>
	bool draw_custom_hint() const override;
	bool has_custom_hint() const override { return m_hint_index >= 0; }

private:
	static constexpr int column_count = 3;

	/// <summary>Sorts the players into the three columns by side, each by name.</summary>
	void build_columns();
	/// <summary>Returns how many rows a column can scroll past.</summary>
	int scroll_range(int column) const;
	/// <summary>Draws one column: its heading with the count, its inset, its scrollbar, then (clipped) its names.</summary>
	void draw_column(const hb::client::kit_dialog& kit, int column);
	/// <summary>Draws the teleport question: a modal box at the dialog's centre with the question and Yes and No.</summary>
	void draw_confirm();
	/// <summary>Moves a column's scroll by the wheel or the dragged thumb while this dialog is on top.</summary>
	void handle_scroll_input(const hb::client::kit_dialog& kit);
	/// <summary>Returns the player under the mouse in a column, or nullptr.</summary>
	const hb::client::online_player* player_under_mouse(int column) const;
	/// <summary>Draws the tooltip of a player that joined since the last snapshot: its name and that its detail comes with
	/// the next one.</summary>
	void draw_pending_hint(const hb::client::online_player& player) const;

	static ui_rect panel_rect(int column);
	static ui_rect track_rect(int column);
	static ui_rect row_rect(int column, int row);
	static hb::client::kit_rect to_kit(const ui_rect& r) { return {r.x, r.y, r.w, r.h}; }

	std::vector<hb::client::online_player> m_players;
	std::vector<hb::client::online_player> m_pending;   // the pages received of a list not yet complete
	std::array<std::vector<int>, column_count> m_columns{};   // indices into m_players
	std::array<int, column_count> m_scroll{};
	bool m_detail = false;
	bool m_has_list = false;        // a snapshot arrived: the cache is usable and deltas apply
	bool m_open_requested = false;  // a typed /online with no cache waits for its list
	bool m_confirming = false;      // the teleport question is open: the list beneath takes no input
	std::string m_confirm_name;     // by name: a refreshed list keeps no row index
	int m_drag_column = -1;         // the column whose thumb a press took, -1 none
	bool m_was_typing = false;      // chat or text input was active at the last on_update (Esc then was the input's)
	int m_hint_index = -1;         // the hovered player with detail (index into m_players) this frame, -1 none
	std::uint32_t m_refresh_ms = 0;        // the server's /online cooldown, from the last list
	std::uint32_t m_last_list_ms = 0;      // GameClock time the last list arrived
	std::uint32_t m_next_refresh_ms = 0;   // GameClock time of the next quiet refresh
	// Past the cooldown, so the clocks' rounding never makes a refresh early
	static constexpr std::uint32_t refresh_margin_ms = 250;

	// The teleport question's box, dialog-relative (centred), and its parts, box-relative
	static constexpr ui_rect confirm_box{160, 110, 280, 110};
	static constexpr hb::client::kit_rect confirm_inset{14, 14, 252, 50};
	static constexpr ui_rect btn_yes{confirm_box.x + confirm_box.w / 2 - 80, confirm_box.y + 76, 74, 20};
	static constexpr ui_rect btn_no{confirm_box.x + confirm_box.w / 2 + 6, confirm_box.y + 76, 74, 20};
};
