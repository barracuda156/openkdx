#include "user_list.hpp"

#include "app.hpp"
#include "icons.hpp"
#include "widgets/kdx_menu.hpp"

UserRows::UserRows(App &a, void *parent) : app(a)
{
	list = KdxListNew(parent);
	KdxListAddColumn(list, "Name", 0);
	KdxListHideHeader(list);
	// The icon, a pixel above and below it, and a line between the rows.
	KdxListSetRowHeight(list, kdx::kUserIconSide + 3);
	AG_SetEvent(list, "list-activated", call<&UserRows::openPrivateMessage>, "%p", this);
	AG_SetEvent(list, "list-context", [](AG_Event *event) {
		static_cast<UserRows *>(AG_PTR(1))->showContextMenu(AG_INT(2), AG_INT(3), AG_INT(4));
	}, "%p", this);
}

void UserRows::apply(const std::vector<kdx::User> &users)
{
	const int row = KdxListSelected(list);
	const auto keep = row != -1 ? shown[row].id : 0;
	int selectedRow = -1;
	shown = users;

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

void UserRows::openPrivateMessage()
{
	const int row = KdxListSelected(list);
	if (row != -1)
		app.openPrivateMessage(shown[row]);
}

void UserRows::showContextMenu(int row, int x, int y)
{
	if (row == -1)
		return;
	KdxMenuItem item;
	item.label = "Private Message...";
	item.action = [this, user = shown[row]] { app.openPrivateMessage(user); };
	KdxMenuPopup(list, x, y, {item});
}

UserList::UserList(App &a) : UserList(a, makeWindow("KDX User List"))
{
}

UserList::UserList(App &a, WindowParts parts) : window(parts.window), rows(a, parts.body)
{
	placeWindow(window, 1040, 40, 230, 260);
}
