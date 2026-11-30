#pragma once
#include "dialog_box.h"
#include "net/net_constants.h"
#include <cstdint>
#include <string>
#include <string_view>

class DialogBox_Party : public IDialogBox
{
public:
	DialogBox_Party(CGame* game);
	~DialogBox_Party() override = default;

	void on_draw() override;
	bool on_click() override;
	bool on_enable(int type, int64_t v1, int v2, std::string_view string) override;

	enum class mode : uint8_t
	{
		main_menu = 0,
		invited = 1,
		pointing = 2,
		join_requested = 3,
		member_list = 4,
		leaving = 5,
		withdrawn = 6,
		party_full = 7,
		failed = 8,
		already_in_party = 9,
		disbanded = 10,
		confirm_leave = 11,
	};

	mode m_mode{mode::main_menu};
	std::string m_leader_name;

	void reset_members();
	bool add_member_name(std::string_view name);
	void set_name_list(int count, const char* data, int name_len);
	bool remove_member_name(std::string_view name);
	void clear_name_list();
	bool is_party_member(std::string_view name) const;

private:
	void draw_main_menu(short sX, short sY, short size_x);
	void draw_invited(short sX, short sY, short size_x);
	void draw_pointing(short sX, short sY, short size_x);
	void draw_join_requested(short sX, short sY, short size_x);
	void draw_member_list(short sX, short sY, short size_x);
	void draw_leaving(short sX, short sY, short size_x);
	void draw_withdrawn(short sX, short sY, short size_x);
	void draw_party_full(short sX, short sY, short size_x);
	void draw_failed(short sX, short sY, short size_x);
	void draw_already_in_party(short sX, short sY, short size_x);
	void draw_disbanded(short sX, short sY, short size_x);
	void draw_confirm_leave(short sX, short sY, short size_x);
	/// <summary>Draws a menu link, lit under the mouse and greyed out when not enabled.</summary>
	/// <tags>party, menu link</tags>
	void draw_menu_link(bool enabled, const ui_rect& area, short sX, int y, short size_x, std::string_view text);
	void draw_left_button(short sX, short sY, int hover_frame, int frame);
	void draw_right_button(short sX, short sY, int hover_frame, int frame);

	bool click_main_menu();
	bool click_invited();
	bool click_back_to_menu();
	bool click_join_requested();
	bool click_confirm_leave();
	void answer_invitation(uint8_t accept);

	struct PartyMember { char status = 0; std::string name; };
	PartyMember m_members[hb::shared::limits::MaxPartyMembers]{};

	struct PartyName { std::string name; };
	PartyName m_name_list[hb::shared::limits::MaxPartyMembers + 1]{};

	static constexpr ui_rect btn_left{30, 292, 75, 21};
	static constexpr ui_rect btn_right{154, 292, 75, 21};
	static constexpr ui_rect link_create{81, 81, 114, 19};
	static constexpr ui_rect link_leave{81, 101, 114, 19};
	static constexpr ui_rect link_members{81, 121, 114, 19};
};
