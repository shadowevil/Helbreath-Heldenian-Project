#pragma once
#include "dialog_box.h"
#include <string_view>

class DialogBox_GuildOperation : public IDialogBox
{
public:
	DialogBox_GuildOperation(CGame* game);
	~DialogBox_GuildOperation() override = default;

	void on_draw() override;
	bool on_click() override;

	void put(std::string_view name, char op_mode);
	void shift();
	void reset();
};
