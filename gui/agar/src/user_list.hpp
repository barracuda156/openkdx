#pragma once

#include "ui.hpp"

#include <kdx/events.hpp>

struct UserList {
	UserList();

	void apply(const kdx::UserListChanged &change);

	AG_Window *window;
	AG_Table *table;
};
