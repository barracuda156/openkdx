#pragma once

#include "ui.hpp"
#include "widgets/kdx_list.hpp"

#include <kdx/events.hpp>

#include <vector>

struct UserList {
	UserList();

	void apply(const kdx::UserListChanged &change);

	AG_Window *window;
	KdxList *list;
	std::vector<kdx::User> shown;
};
