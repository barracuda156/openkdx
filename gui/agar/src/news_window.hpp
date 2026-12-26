#pragma once

#include "ui.hpp"
#include "widgets/kdx_list.hpp"

#include <kdx/client.hpp>

#include <vector>

struct NewsWindow {
	explicit NewsWindow(kdx::Client &client);

	void apply(const kdx::NewsGroupList &list);
	void apply(const kdx::NewsMessageList &list);
	void apply(const kdx::NewsBody &body);
	void clear();

	void refresh();
	void openGroup();
	void openMessage();

	kdx::Client &client;
	AG_Window *window;
	KdxList *groupList;
	KdxList *messageList;
	AG_Textbox *body;

	std::vector<kdx::NewsGroup> groups;
	std::vector<kdx::NewsMessage> messages;
};
