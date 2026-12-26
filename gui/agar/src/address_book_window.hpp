#pragma once

#include "ui.hpp"
#include "widgets/kdx_list.hpp"

#include <kdx/address_book.hpp>

#include <vector>

class App;

// The bookmarks, with New, Edit, Connect and Delete under them and in the menu
// of a right click. A double click or Return on one connects to it.
struct AddressBookWindow {
	explicit AddressBookWindow(App &app);

	// Row -1 selects nothing.
	void fill(const std::vector<kdx::Bookmark> &bookmarks, int selectedRow);
	int selected() const { return KdxListSelected(list); }

	AG_Window *window;
	KdxList *list;
};
