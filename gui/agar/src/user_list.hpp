#pragma once

#include "ui.hpp"
#include "widgets/kdx_list.hpp"

#include <kdx/events.hpp>

#include <vector>

class App;

// A list of users, each on a row of their own colours with their icon. A
// double click or "Private Message..." on the context menu opens a private
// message.
struct UserRows {
	UserRows(App &app, void *parent);

	void apply(const std::vector<kdx::User> &users);
	void openPrivateMessage();
	void showContextMenu(int row, int x, int y);

	App &app;
	KdxList *list;
	std::vector<kdx::User> shown;
};

struct UserList {
	explicit UserList(App &app);

	void apply(const kdx::UserListChanged &change) { rows.apply(change.users); }

	AG_Window *window;
	UserRows rows;

private:
	UserList(App &app, WindowParts parts);
};
