#pragma once

#include "ui.hpp"
#include "widgets/kdx_list.hpp"

#include <kdx/events.hpp>

#include <vector>

class App;

// Each user on a row of their own colours, with their icon. A double click
// or "Private Message..." on the context menu opens a private message.
struct UserList {
	explicit UserList(App &app);

	void apply(const kdx::UserListChanged &change);
	void openPrivateMessage();
	void showContextMenu(int row, int x, int y);

	App &app;
	AG_Window *window;
	KdxList *list;
	std::vector<kdx::User> shown;
};
