#include "address_book_window.hpp"

#include "app.hpp"
#include "widgets/kdx_menu.hpp"

#include <utility>

// "list-context": the row, or -1 for the empty area, and the pointer.
static void showContextMenu(AG_Event *event)
{
	App *app = static_cast<App *>(AG_PTR(1));
	std::vector<KdxMenuItem> items;
	if (AG_INT(2) != -1) {
		items.push_back({"Connect", [app] { app->openBookmarkInConnect(); }});
		items.push_back({"Edit...", [app] { app->editBookmark(); }});
		items.push_back({"Delete", [app] { app->deleteBookmark(); }});
		items.push_back({});
	}
	items.push_back({"New Bookmark...", [app] { app->newBookmark(); }});
	KdxMenuPopup(AG_SELF(), AG_INT(3), AG_INT(4), std::move(items));
}

AddressBookWindow::AddressBookWindow(App &app)
{
	auto [win, body] = makeWindow("KDX Address Book");
	window = win;

	list = KdxListNew(body);
	KdxListAddColumn(list, "Name", 0);
	KdxListAddColumn(list, "Type", 60);
	AG_SetEvent(list, "list-activated", call<&App::connectBookmark>, "%p", &app);
	AG_SetEvent(list, "list-context", showContextMenu, "%p", &app);

	AG_Box *row = makeButtonRow(body);
	makeButton(row, "New", call<&App::newBookmark>, &app);
	makeButton(row, "Edit", call<&App::editBookmark>, &app);
	makeButton(row, "Connect", call<&App::openBookmarkInConnect>, &app);
	makeButton(row, "Delete", call<&App::deleteBookmark>, &app);

	placeWindow(window, 180, 10, 280, 240);
}

void AddressBookWindow::fill(const std::vector<kdx::Bookmark> &bookmarks, int selectedRow)
{
	std::vector<KdxListRow> rows;
	rows.reserve(bookmarks.size());
	for (const kdx::Bookmark &b : bookmarks)
		rows.push_back({printable(b.name), b.tracker ? "Tracker" : "Server"});
	KdxListSetRows(list, std::move(rows));
	KdxListSelect(list, selectedRow);
}
