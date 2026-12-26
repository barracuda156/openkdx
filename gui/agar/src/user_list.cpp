#include "user_list.hpp"

#include "app.hpp"
#include "icons.hpp"
#include "widgets/kdx_menu.hpp"

UserList::UserList(App &a) : app(a)
{
	auto [win, body] = makeWindow("KDX User List");
	window = win;
	list = KdxListNew(body);
	KdxListAddColumn(list, "Name", 0);
	KdxListHideHeader(list);
	// The icon, a pixel above and below it, and a line between the rows.
	KdxListSetRowHeight(list, kdx::kUserIconSide + 3);
	AG_SetEvent(list, "list-activated", call<&UserList::openPrivateMessage>, "%p", this);
	AG_SetEvent(list, "list-context", [](AG_Event *event) {
		static_cast<UserList *>(AG_PTR(1))->showContextMenu(AG_INT(2), AG_INT(3), AG_INT(4));
	}, "%p", this);
	placeWindow(window, 1040, 40, 230, 260);
}

void UserList::apply(const kdx::UserListChanged &change)
{
	const int row = KdxListSelected(list);
	const auto keep = row != -1 ? shown[row].id : 0;
	int selectedRow = -1;
	shown = change.users;

	KdxListClearIcons(list);
	std::vector<KdxListRow> rows;
	std::vector<KdxListLook> looks;
	for (const kdx::User &u : shown) {
		if (row != -1 && u.id == keep)
			selectedRow = static_cast<int>(rows.size());
		rows.push_back({printable(u.name)});
		KdxListLook look;
		look.ownColors = true;
		look.text = u.foreground;
		look.background = u.background;
		if (AG_Surface *icon = makeUserIcon(u.icon))
			look.icon = KdxListAddIcon(list, icon);
		looks.push_back(look);
	}
	KdxListSetRows(list, std::move(rows), std::move(looks));
	KdxListSelect(list, selectedRow);
}

void UserList::openPrivateMessage()
{
	const int row = KdxListSelected(list);
	if (row != -1)
		app.openPrivateMessage(shown[row]);
}

void UserList::showContextMenu(int row, int x, int y)
{
	if (row == -1)
		return;
	KdxMenuItem item;
	item.label = "Private Message...";
	item.action = [this, user = shown[row]] { app.openPrivateMessage(user); };
	KdxMenuPopup(list, x, y, {item});
}
